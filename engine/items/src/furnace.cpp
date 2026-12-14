#include "dc/items/furnace.hpp"

// TODO(Furnace): stubs until the furnace implementation lands.

namespace dc::items {

RecipeId smeltingRecipeFor(const Content&, const ItemStack&) { return kNoRecipe; }

bool furnaceAccepts(const Content&, u32 slot, const ItemStack& stack) {
    return stack.empty() || slot == kFurnaceInput;
}

bool stepFurnace(const Content&, FurnaceState&, f32, f32) { return false; }

std::string encodeFurnaces(std::span<const SavedFurnace>, const ItemRegistry&) { return "dcfurnaces 1\n"; }

std::vector<SavedFurnace> decodeFurnaces(std::string_view, const ItemRegistry&, std::vector<std::string>*) {
    return {};
}

} // namespace dc::items
