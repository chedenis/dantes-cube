#include "dc/items/campfire.hpp"

namespace dc::items {

// TODO(WSD): campfire cooking and saves.
RecipeId campfireRecipeFor(const Content& content, ItemId item) {
    (void)content;
    (void)item;
    return kNoRecipe;
}

bool addToCampfire(const Content& content, CampfireState& campfire, ItemId item) {
    (void)content;
    (void)campfire;
    (void)item;
    return false;
}

void stepCampfire(const Content& content, CampfireState& campfire, f32 dt, f32 cookSeconds,
                  std::vector<ItemStack>& done) {
    (void)content;
    (void)campfire;
    (void)dt;
    (void)cookSeconds;
    (void)done;
}

std::string encodeCampfires(std::span<const SavedCampfire> campfires, const ItemRegistry& items) {
    (void)campfires;
    (void)items;
    return "dccampfires 1\n";
}

std::vector<SavedCampfire> decodeCampfires(std::string_view text, const ItemRegistry& items,
                                           std::vector<std::string>* warnings) {
    (void)text;
    (void)items;
    (void)warnings;
    return {};
}

} // namespace dc::items
