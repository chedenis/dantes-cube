#include "dc/items/furnace.hpp"

#include <algorithm>
#include <charconv>
#include <format>

namespace dc::items {
namespace {

// Whether the recipe's output fits on top of what the output slot holds.
bool outputFits(const Content& content, const ItemStack& slot, const ItemStack& out) {
    if (slot.empty())
        return true;
    if (slot.item != out.item || slot.instance != 0)
        return false;
    return u32{slot.count} + out.count <= content.items.maxStack(out.item);
}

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

RecipeId smeltingRecipeFor(const Content& content, const ItemStack& input) {
    if (input.empty())
        return kNoRecipe;
    const std::vector<Recipe>& all = content.recipes.all();
    for (usize i = 0; i < all.size(); ++i) {
        const Recipe& r = all[i];
        if (r.smelting && r.inputs.size() == 1 && r.inputs[0].item == input.item && r.inputs[0].count <= input.count)
            return static_cast<RecipeId>(i);
    }
    return kNoRecipe;
}

bool furnaceAccepts(const Content& content, u32 slot, const ItemStack& stack) {
    if (stack.empty())
        return true;
    switch (slot) {
    case kFurnaceInput: return true;
    case kFurnaceFuel: return content.fuelSmelts(stack.item) > 0.0f;
    default: return false;
    }
}

bool stepFurnace(const Content& content, FurnaceState& f, f32 dt, f32 smeltSeconds) {
    // Half a step of slack on both timers: the burn and the cook are sums of
    // the same f32 step, so "coal smelts 8 items" holds despite rounding.
    const f32 slack = dt * 0.5f;
    bool changed = false;
    ItemStack& input = f.slots[kFurnaceInput];
    ItemStack& fuel = f.slots[kFurnaceFuel];
    ItemStack& output = f.slots[kFurnaceOutput];
    const RecipeId id = smeltingRecipeFor(content, input);
    const Recipe* recipe = id == kNoRecipe ? nullptr : &content.recipes.get(id);
    const bool canCook = recipe && outputFits(content, output, recipe->output);

    if (!f.burning() && canCook && !fuel.empty()) {
        const f32 smelts = content.fuelSmelts(fuel.item);
        if (smelts > 0.0f) {
            f.burnTotal = smelts * smeltSeconds;
            f.burnLeft = f.burnTotal;
            if (--fuel.count == 0)
                fuel = {};
            changed = true;
        }
    }
    if (f.burning()) {
        f.burnLeft -= dt;
        if (f.burnLeft <= slack)
            f.burnLeft = 0.0f;
        if (canCook) {
            f.cookSeconds += dt;
            if (f.cookSeconds >= smeltSeconds - slack) {
                f.cookSeconds = 0.0f;
                input.count = static_cast<u16>(input.count - recipe->inputs[0].count);
                if (input.count == 0)
                    input = {};
                if (output.empty())
                    output = recipe->output;
                else
                    output.count = static_cast<u16>(output.count + recipe->output.count);
                changed = true;
            }
        } else {
            f.cookSeconds = 0.0f;
        }
    } else {
        // Out of fuel: the half-cooked item cools down twice as fast.
        f.cookSeconds = canCook ? std::max(0.0f, f.cookSeconds - 2.0f * dt) : 0.0f;
    }
    return changed;
}

std::string encodeFurnaces(std::span<const SavedFurnace> furnaces, const ItemRegistry& items) {
    std::string out = "dcfurnaces 1\n";
    for (const SavedFurnace& sf : furnaces) {
        const FurnaceState& f = sf.state;
        out += std::format("furnace {} {} {}\n", sf.voxel.x, sf.voxel.y, sf.voxel.z);
        if (f.burning())
            out += std::format("burn {} {}\n", f.burnLeft, f.burnTotal);
        if (f.cookSeconds > 0.0f)
            out += std::format("cook {}\n", f.cookSeconds);
        for (u32 i = 0; i < kFurnaceSlots; ++i) {
            const ItemStack& s = f.slots[i];
            if (s.empty() || !items.valid(s.item))
                continue;
            out += std::format("slot {} {} {}\n", i, items.info(s.item).name, s.count);
        }
        out += "end\n";
    }
    return out;
}

std::vector<SavedFurnace> decodeFurnaces(std::string_view text, const ItemRegistry& items,
                                         std::vector<std::string>* warnings) {
    std::vector<SavedFurnace> out;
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
        if (key.empty() || key == "dcfurnaces")
            continue;
        if (key == "furnace") {
            ivec3 v;
            if (!parse(nextWord(rest), v.x) || !parse(nextWord(rest), v.y) || !parse(nextWord(rest), v.z)) {
                warn(lineNo, "bad furnace position");
                open = false;
                continue;
            }
            out.push_back({v, {}});
            open = true;
            continue;
        }
        if (key == "end") {
            open = false;
            continue;
        }
        if (!open) {
            warn(lineNo, "'" + std::string(key) + "' outside a furnace");
            continue;
        }
        FurnaceState& f = out.back().state;
        if (key == "burn") {
            f32 left = 0.0f, total = 0.0f;
            if (parse(nextWord(rest), left) && parse(nextWord(rest), total) && left >= 0.0f && total >= left) {
                f.burnLeft = left;
                f.burnTotal = total;
            } else {
                warn(lineNo, "bad burn");
            }
        } else if (key == "cook") {
            f32 cook = 0.0f;
            if (parse(nextWord(rest), cook) && cook >= 0.0f)
                f.cookSeconds = cook;
            else
                warn(lineNo, "bad cook");
        } else if (key == "slot") {
            u32 index = 0, count = 0;
            const std::string_view is = nextWord(rest);
            const std::string_view name = nextWord(rest);
            if (!parse(is, index) || index >= kFurnaceSlots || !parse(nextWord(rest), count) || count == 0 ||
                count > 0xFFFF) {
                warn(lineNo, "bad slot");
                continue;
            }
            const auto item = items.find(name);
            if (!item || *item == kNoItem) {
                warn(lineNo, "unknown item '" + std::string(name) + "'");
                continue;
            }
            f.slots[index] = {*item, static_cast<u16>(std::min<u32>(count, items.maxStack(*item))), 0, 0};
        } else {
            warn(lineNo, "unknown key '" + std::string(key) + "'");
        }
    }
    return out;
}

} // namespace dc::items
