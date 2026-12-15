#pragma once
// The recipe book on the inventory screen: which recipes to show, in what
// order, and what the player still needs for each. Pure (no drawing), so the
// inventory screen, tests and benchmarks share it.
//
//   * Only recipes the player can make where they are: by hand in the
//     inventory, by hand or at the station at a station (right click a
//     workbench). Furnace and smithing recipes live in those blocks' screens.
//   * Tabs sort recipes by what they make: building blocks, tools and combat
//     gear, food, materials.
//   * Recipes that make the same item are one entry (planks from any log,
//     sticks from any planks): the entry shows the variant the player can
//     make now, else the one they are closest to.
//   * Order: ready to craft, then "has everything but needs a workbench
//     nearby", then the rest by how much of the inputs the player has.
//     Content order breaks ties, so the
//     list does not jump around while nothing changes.
//   * "Craftable only" keeps the first two groups. A search matches the item's
//     name (any tab), case-insensitively.
#include <functional>
#include <string>
#include <string_view>
#include <vector>

#include "dc/core/types.hpp"
#include "dc/items/content.hpp"
#include "dc/items/inventory.hpp"

namespace dc::game {

enum class RecipeTab : u8 { All, Building, Gear, Food, Materials, Count };
inline constexpr u32 kRecipeTabs = static_cast<u32>(RecipeTab::Count);
const char* recipeTabName(RecipeTab tab);
// The tab a recipe belongs to (never All; furnace recipes say Materials).
RecipeTab recipeTabOf(const items::Content& content, const items::Recipe& recipe);

enum class RecipeState : u8 {
    Ready,        // has the inputs, and the station (if any) is in reach
    NeedsStation, // has the inputs, but the station is not in reach
    Missing,      // short of some input
    Elsewhere,    // made in a furnace or at a smithing table, never from here
};

struct RecipeEntry {
    items::RecipeId recipe = items::kNoRecipe; // the variant shown
    items::ItemId output = items::kNoItem;
    RecipeState state = RecipeState::Missing;
    u32 times = 0;        // crafts the inputs allow (Ready / NeedsStation), capped at 64
    f32 progress = 0.0f;  // share of the input items the player has, 0..1
    u16 variants = 1;     // recipes for this output in the list
};

struct RecipeBookQuery {
    RecipeTab tab = RecipeTab::All;
    bool craftableOnly = false;
    std::string_view search; // empty = everything; otherwise any tab
    // The station the player is using (a workbench), or kInvalidBlock in the
    // inventory: recipes for other stations are left out.
    world::BlockId station = world::kInvalidBlock;
};
// Whether the book shows `recipe` at `station` (kInvalidBlock = by hand).
bool recipeMadeAt(const items::Recipe& recipe, world::BlockId station);

// Whether a station block (a recipe's stationBlock) is in reach.
using StationTest = std::function<bool(world::BlockId)>;

// How many times the inventory could craft `recipe` (inputs only), up to `cap`.
u32 craftableTimes(const items::Inventory& inv, const items::Recipe& recipe, u32 cap = 64);
// The state of one recipe for this inventory.
RecipeState recipeState(const items::Content& content, const items::Inventory& inv, const items::Recipe& recipe,
                        const StationTest& stationNear);

std::vector<RecipeEntry> buildRecipeBook(const items::Content& content, const items::Inventory& inv,
                                         const RecipeBookQuery& query, const StationTest& stationNear);

// Case-insensitive substring match (ASCII).
bool matchesSearch(std::string_view name, std::string_view search);

} // namespace dc::game
