#include "dc/items/campfire.hpp"

#include <charconv>
#include <format>

namespace dc::items {
namespace {

std::string_view nextWord(std::string_view& s) {
    while (!s.empty() && (s.front() == ' ' || s.front() == '\t'))
        s.remove_prefix(1);
    usize n = 0;
    while (n < s.size() && s[n] != ' ' && s[n] != '\t')
        ++n;
    const std::string_view w = s.substr(0, n);
    s.remove_prefix(n);
    return w;
}

template <class T> bool parse(std::string_view s, T& out) {
    auto [p, ec] = std::from_chars(s.data(), s.data() + s.size(), out);
    return ec == std::errc{} && p == s.data() + s.size() && !s.empty();
}

} // namespace

RecipeId campfireRecipeFor(const Content& content, ItemId item) {
    if (!content.items.valid(item) || !content.items.info(item).isFood())
        return kNoRecipe;
    const std::vector<Recipe>& all = content.recipes.all();
    for (usize i = 0; i < all.size(); ++i) {
        const Recipe& r = all[i];
        if (r.smelting && r.inputs.size() == 1 && r.inputs[0].item == item && r.inputs[0].count == 1)
            return static_cast<RecipeId>(i);
    }
    return kNoRecipe;
}

bool addToCampfire(const Content& content, CampfireState& c, ItemId item) {
    if (campfireRecipeFor(content, item) == kNoRecipe)
        return false;
    for (u32 i = 0; i < kCampfireSpots; ++i) {
        if (c.spots[i] == kNoItem) {
            c.spots[i] = item;
            c.cooked[i] = 0.0f;
            return true;
        }
    }
    return false;
}

void stepCampfire(const Content& content, CampfireState& c, f32 dt, f32 cookSeconds, std::vector<ItemStack>& done) {
    const f32 slack = dt * 0.5f;
    for (u32 i = 0; i < kCampfireSpots; ++i) {
        if (c.spots[i] == kNoItem)
            continue;
        const RecipeId id = campfireRecipeFor(content, c.spots[i]);
        if (id == kNoRecipe) { // content changed under a save: give the raw item back
            done.push_back({c.spots[i], 1, 0, 0});
            c.spots[i] = kNoItem;
            c.cooked[i] = 0.0f;
            continue;
        }
        c.cooked[i] += dt;
        if (c.cooked[i] >= cookSeconds - slack) {
            done.push_back(content.recipes.get(id).output);
            c.spots[i] = kNoItem;
            c.cooked[i] = 0.0f;
        }
    }
}

std::string encodeCampfires(std::span<const SavedCampfire> campfires, const ItemRegistry& items) {
    std::string out = "dccampfires 1\n";
    for (const SavedCampfire& sc : campfires) {
        out += std::format("campfire {} {} {}\n", sc.voxel.x, sc.voxel.y, sc.voxel.z);
        for (u32 i = 0; i < kCampfireSpots; ++i) {
            const ItemId it = sc.state.spots[i];
            if (it == kNoItem || !items.valid(it))
                continue;
            out += std::format("spot {} {} {}\n", i, items.info(it).name, sc.state.cooked[i]);
        }
        out += "end\n";
    }
    return out;
}

std::vector<SavedCampfire> decodeCampfires(std::string_view text, const ItemRegistry& items,
                                           std::vector<std::string>* warnings) {
    std::vector<SavedCampfire> out;
    auto warn = [&](usize line, std::string msg) {
        if (warnings)
            warnings->push_back(std::format("line {}: {}", line, msg));
    };
    bool open = false;
    usize lineNo = 0;
    while (!text.empty()) {
        ++lineNo;
        const usize nl = text.find('\n');
        std::string_view line = text.substr(0, nl);
        text.remove_prefix(nl == std::string_view::npos ? text.size() : nl + 1);
        if (!line.empty() && line.back() == '\r')
            line.remove_suffix(1);
        std::string_view rest = line;
        const std::string_view key = nextWord(rest);
        if (key.empty() || key == "dccampfires")
            continue;
        if (key == "campfire") {
            ivec3 v;
            if (!parse(nextWord(rest), v.x) || !parse(nextWord(rest), v.y) || !parse(nextWord(rest), v.z)) {
                warn(lineNo, "bad campfire position");
                open = false;
                continue;
            }
            out.push_back({v, {}});
            open = true;
        } else if (key == "end") {
            open = false;
        } else if (!open) {
            warn(lineNo, "'" + std::string(key) + "' outside a campfire");
        } else if (key == "spot") {
            u32 index = 0;
            f32 cooked = 0.0f;
            const std::string_view is = nextWord(rest);
            const std::string_view name = nextWord(rest);
            if (!parse(is, index) || index >= kCampfireSpots || !parse(nextWord(rest), cooked) || cooked < 0.0f) {
                warn(lineNo, "bad spot");
                continue;
            }
            const auto item = items.find(name);
            if (!item || *item == kNoItem) {
                warn(lineNo, "unknown item '" + std::string(name) + "'");
                continue;
            }
            out.back().state.spots[index] = *item;
            out.back().state.cooked[index] = cooked;
        } else {
            warn(lineNo, "unknown key '" + std::string(key) + "'");
        }
    }
    return out;
}

} // namespace dc::items
