#pragma once
// Furnaces: a block with three slots (input, fuel, output) that the server
// ticks. Fuel burns for a number of smelts (the content file's [fuel]
// section: coal 8, a log 1.5, a stick 0.5); while it burns, the item in the
// input slot cooks for SimConfig::smeltSeconds and turns into the output of
// its smelting recipe (a recipe with station = furnace). A new fuel item is
// lit only when there is something to cook and room for the result, so fuel
// is never wasted on an empty furnace; a burn that has started runs out even
// if the input is taken away.
//
// Pure data plus rules, like Inventory: the sim owns the furnaces (by voxel),
// replicates them to players who have one open and saves them with the world.
//
// Saved as text, items by name (like players.dcp):
//
//     dcfurnaces 1
//     furnace 12 31 -4
//     burn 6.5 15
//     cook 3.25
//     slot 0 iron_ore 5
//     slot 1 coal 3
//     end

#include <array>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "dc/core/types.hpp"
#include "dc/items/content.hpp"
#include "dc/items/item.hpp"

namespace dc::items {

inline constexpr u32 kFurnaceInput = 0;
inline constexpr u32 kFurnaceFuel = 1;
inline constexpr u32 kFurnaceOutput = 2;
inline constexpr u32 kFurnaceSlots = 3;

struct FurnaceState {
    std::array<ItemStack, kFurnaceSlots> slots{};
    f32 burnLeft = 0.0f;    // seconds left on the fuel item that is burning
    f32 burnTotal = 0.0f;   // seconds that fuel item burns in all (for the flame gauge)
    f32 cookSeconds = 0.0f; // progress on the item in the input slot

    bool burning() const { return burnLeft > 0.0f; }
    bool empty() const {
        for (const ItemStack& s : slots)
            if (!s.empty())
                return false;
        return true;
    }
    bool operator==(const FurnaceState&) const = default;
};

// The smelting recipe that cooks `input` (its single input is that item and
// the stack holds at least the recipe's count), or kNoRecipe.
RecipeId smeltingRecipeFor(const Content& content, const ItemStack& input);

// Whether `stack` may be put into furnace slot `slot`: anything into the
// input, only fuel into the fuel slot, nothing into the output.
bool furnaceAccepts(const Content& content, u32 slot, const ItemStack& stack);

// Advances a furnace by `dt` seconds; one smelt takes `smeltSeconds`.
// Returns true when its slots changed (fuel lit, an item smelted).
bool stepFurnace(const Content& content, FurnaceState& furnace, f32 dt, f32 smeltSeconds);

struct SavedFurnace {
    ivec3 voxel{0};
    FurnaceState state;
};

std::string encodeFurnaces(std::span<const SavedFurnace> furnaces, const ItemRegistry& items);

// Malformed lines and unknown items are skipped and reported in `warnings`.
std::vector<SavedFurnace> decodeFurnaces(std::string_view text, const ItemRegistry& items,
                                         std::vector<std::string>* warnings = nullptr);

} // namespace dc::items
