#pragma once
// Campfires: a block that cooks up to four raw foods at once with no fuel.
// Using the campfire while holding a raw food puts one on a free spot; each
// cooks for SimConfig::campfireCookSeconds and then pops off the fire as a
// dropped item. A campfire cooks what a furnace would cook (the smelting
// recipe for that item), but only food.
//
// Pure data plus rules: the sim owns campfires by voxel and saves them with
// the world (campfires.dcf, text, items by name):
//
//     dccampfires 1
//     campfire 12 31 -4
//     spot 0 raw_venison 12.5
//     end

#include <array>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "dc/core/types.hpp"
#include "dc/items/content.hpp"
#include "dc/items/item.hpp"

namespace dc::items {

inline constexpr u32 kCampfireSpots = 4;

struct CampfireState {
    std::array<ItemId, kCampfireSpots> spots{};   // kNoItem = free
    std::array<f32, kCampfireSpots> cooked{};     // seconds each spot has cooked

    bool empty() const {
        for (ItemId i : spots)
            if (i != kNoItem)
                return false;
        return true;
    }
    bool operator==(const CampfireState&) const = default;
};

// The smelting recipe that cooks one `item` on a campfire (the item is food
// and has a single-item smelting recipe), or kNoRecipe.
RecipeId campfireRecipeFor(const Content& content, ItemId item);

// Puts one `item` on a free spot. False when it can't be cooked or no spot is free.
bool addToCampfire(const Content& content, CampfireState& campfire, ItemId item);

// Advances `dt` seconds; every spot done cooking is freed and its recipe
// output appended to `done`.
void stepCampfire(const Content& content, CampfireState& campfire, f32 dt, f32 cookSeconds,
                  std::vector<ItemStack>& done);

struct SavedCampfire {
    ivec3 voxel{0};
    CampfireState state;
};

std::string encodeCampfires(std::span<const SavedCampfire> campfires, const ItemRegistry& items);

// Malformed lines and unknown items are skipped and reported in `warnings`.
std::vector<SavedCampfire> decodeCampfires(std::string_view text, const ItemRegistry& items,
                                           std::vector<std::string>* warnings = nullptr);

} // namespace dc::items
