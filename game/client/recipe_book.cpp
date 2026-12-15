#include "recipe_book.hpp"

#include <algorithm>
#include <cctype>
#include <unordered_map>

namespace dc::game {

const char* recipeTabName(RecipeTab tab) {
    switch (tab) {
    case RecipeTab::All: return "All recipes";
    case RecipeTab::Building: return "Building";
    case RecipeTab::Gear: return "Equipment";
    case RecipeTab::Food: return "Food";
    case RecipeTab::Materials: return "Materials";
    case RecipeTab::Furnace: return "Furnace";
    default: return "";
    }
}

RecipeTab recipeTabOf(const items::Content& content, const items::Recipe& recipe) {
    if (recipe.smelting)
        return RecipeTab::Furnace;
    if (!content.items.valid(recipe.output.item))
        return RecipeTab::Materials;
    const items::ItemDesc& d = content.items.info(recipe.output.item);
    if (d.tool.type != items::ToolType::None || d.isWeapon() || d.isArmor() || d.isShield() ||
        d.kind == items::ItemKind::Tool || d.kind == items::ItemKind::Weapon || d.kind == items::ItemKind::Armor ||
        d.kind == items::ItemKind::Shield)
        return RecipeTab::Gear;
    if (d.isFood() || d.drink.seconds > 0.0f || d.isSplash())
        return RecipeTab::Food;
    if (d.kind == items::ItemKind::Block || d.block != world::kInvalidBlock)
        return RecipeTab::Building;
    return RecipeTab::Materials;
}

namespace {

// Inputs with the same item merged (a recipe may list an item twice).
struct Need {
    items::ItemId item;
    u32 count;
};
std::vector<Need> needsOf(const items::Recipe& r) {
    std::vector<Need> out;
    for (const items::ItemStack& s : r.inputs) {
        auto it = std::find_if(out.begin(), out.end(), [&](const Need& n) { return n.item == s.item; });
        if (it != out.end())
            it->count += s.count;
        else if (s.count > 0)
            out.push_back({s.item, s.count});
    }
    return out;
}

f32 progressOf(const items::Inventory& inv, const std::vector<Need>& needs) {
    u32 have = 0, total = 0;
    for (const Need& n : needs) {
        have += std::min(inv.count(n.item), n.count);
        total += n.count;
    }
    return total > 0 ? static_cast<f32>(have) / static_cast<f32>(total) : 1.0f;
}

u32 rank(RecipeState s) { return static_cast<u32>(s); }

} // namespace

u32 craftableTimes(const items::Inventory& inv, const items::Recipe& recipe, u32 cap) {
    u32 times = cap;
    for (const Need& n : needsOf(recipe))
        times = std::min(times, inv.count(n.item) / n.count);
    return recipe.inputs.empty() ? 0u : times;
}

RecipeState recipeState(const items::Content& content, const items::Inventory& inv, const items::Recipe& recipe,
                        const StationTest& stationNear) {
    (void)content;
    if (recipe.smelting || recipe.smithing)
        return RecipeState::Elsewhere;
    if (craftableTimes(inv, recipe, 1) == 0)
        return RecipeState::Missing;
    if (recipe.stationBlock != world::kInvalidBlock && !(stationNear && stationNear(recipe.stationBlock)))
        return RecipeState::NeedsStation;
    return RecipeState::Ready;
}

bool matchesSearch(std::string_view name, std::string_view search) {
    // Trim spaces around the search.
    while (!search.empty() && search.front() == ' ')
        search.remove_prefix(1);
    while (!search.empty() && search.back() == ' ')
        search.remove_suffix(1);
    if (search.empty())
        return true;
    if (search.size() > name.size())
        return false;
    const auto lower = [](char c) { return static_cast<char>(std::tolower(static_cast<unsigned char>(c))); };
    for (usize i = 0; i + search.size() <= name.size(); ++i) {
        usize k = 0;
        while (k < search.size() && lower(name[i + k]) == lower(search[k]))
            ++k;
        if (k == search.size())
            return true;
    }
    return false;
}

std::vector<RecipeEntry> buildRecipeBook(const items::Content& content, const items::Inventory& inv,
                                         const RecipeBookQuery& query, const StationTest& stationNear) {
    // Stations are few (workbench, smithing table): ask once each.
    std::unordered_map<world::BlockId, bool> near;
    const StationTest cached = [&](world::BlockId b) {
        auto [it, fresh] = near.try_emplace(b, false);
        if (fresh)
            it->second = stationNear && stationNear(b);
        return it->second;
    };
    const bool searching = !query.search.empty() && !matchesSearch("", query.search);
    std::vector<RecipeEntry> out;
    std::unordered_map<items::ItemId, usize> byOutput; // output -> index in out
    const auto& all = content.recipes.all();
    for (usize i = 0; i < all.size(); ++i) {
        const items::Recipe& r = all[i];
        if (!content.items.valid(r.output.item))
            continue;
        if (searching) {
            if (!matchesSearch(content.items.info(r.output.item).displayName, query.search))
                continue;
        } else if (query.tab != RecipeTab::All && recipeTabOf(content, r) != query.tab) {
            continue;
        }
        RecipeEntry e;
        e.recipe = static_cast<items::RecipeId>(i);
        e.output = r.output.item;
        e.state = recipeState(content, inv, r, cached);
        e.times = e.state == RecipeState::Ready || e.state == RecipeState::NeedsStation ? craftableTimes(inv, r) : 0u;
        e.progress = progressOf(inv, needsOf(r));
        if (query.craftableOnly && e.state != RecipeState::Ready && e.state != RecipeState::NeedsStation)
            continue;
        // Furnace recipes stay apart from crafting ones that make the same item.
        const items::ItemId key = r.smelting ? static_cast<items::ItemId>(r.output.item | 0x8000u) : r.output.item;
        auto [it, fresh] = byOutput.try_emplace(key, out.size());
        if (fresh) {
            out.push_back(e);
            continue;
        }
        RecipeEntry& have = out[it->second];
        const bool better = rank(e.state) < rank(have.state) ||
                            (e.state == have.state && (e.times > have.times || e.progress > have.progress));
        const u16 variants = static_cast<u16>(have.variants + 1);
        if (better)
            have = e;
        have.variants = variants;
    }
    std::stable_sort(out.begin(), out.end(), [](const RecipeEntry& a, const RecipeEntry& b) {
        if (a.state != b.state)
            return rank(a.state) < rank(b.state);
        if (a.state == RecipeState::Missing && a.progress != b.progress)
            return a.progress > b.progress;
        return false;
    });
    return out;
}

} // namespace dc::game
