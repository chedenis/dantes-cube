#include "dc/items/brewing.hpp"

#include <algorithm>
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

bool isBottle(const Content& content, ItemId item) {
    for (const BrewRecipe& r : content.brewing)
        if (r.base == item || r.result == item)
            return true;
    return false;
}

// Whether `ingredient` brews any bottle in the stand.
bool brewsSomething(const Content& content, const BrewingState& s, ItemId ingredient) {
    if (ingredient == kNoItem)
        return false;
    for (u32 i = 0; i < kBrewBottles; ++i)
        if (!s.slots[i].empty() && content.brewFor(s.slots[i].item, ingredient))
            return true;
    return false;
}

} // namespace

bool brewingAccepts(const Content& content, u32 slot, const ItemStack& stack) {
    if (stack.empty())
        return true;
    if (slot < kBrewBottles)
        return isBottle(content, stack.item);
    if (slot == kBrewIngredient)
        return content.isBrewingIngredient(stack.item);
    if (slot == kBrewFuel)
        return content.brewingFuel != kNoItem && stack.item == content.brewingFuel;
    return false;
}

bool canBrew(const Content& content, const BrewingState& stand) {
    const ItemStack& ing = stand.slots[kBrewIngredient];
    return !ing.empty() && brewsSomething(content, stand, ing.item);
}

bool stepBrewing(const Content& content, BrewingState& s, f32 dt, f32 brewSeconds) {
    bool changed = false;
    const ItemStack& ing = s.slots[kBrewIngredient];
    if (s.active()) {
        // The ingredient was taken or swapped, or nothing brewable is left: stop.
        if (ing.empty() || ing.item != s.brewing || !brewsSomething(content, s, s.brewing)) {
            s.brewing = kNoItem;
            s.brewSeconds = 0.0f;
            return true;
        }
        s.brewSeconds += dt;
        if (s.brewSeconds < brewSeconds)
            return false;
        for (u32 i = 0; i < kBrewBottles; ++i) {
            ItemStack& b = s.slots[i];
            if (b.empty())
                continue;
            if (const BrewRecipe* r = content.brewFor(b.item, s.brewing))
                b = {r->result, b.count, 0, 0};
        }
        ItemStack& in = s.slots[kBrewIngredient];
        if (--in.count == 0)
            in = {};
        s.brewing = kNoItem;
        s.brewSeconds = 0.0f;
        changed = true;
    }
    // Start the next brew if there is something to brew and fuel for it.
    if (!canBrew(content, s))
        return changed;
    if (s.fuel == 0) {
        ItemStack& f = s.slots[kBrewFuel];
        if (f.empty() || f.item != content.brewingFuel || content.brewsPerFuel == 0)
            return changed;
        if (--f.count == 0)
            f = {};
        s.fuel = content.brewsPerFuel;
    }
    --s.fuel;
    s.brewing = s.slots[kBrewIngredient].item;
    s.brewSeconds = 0.0f;
    return true;
}

std::string encodeBrewingStands(std::span<const SavedBrewingStand> stands, const ItemRegistry& items) {
    std::string out = "dcbrewing 1\n";
    for (const SavedBrewingStand& ss : stands) {
        const BrewingState& s = ss.state;
        out += std::format("stand {} {} {}\n", ss.voxel.x, ss.voxel.y, ss.voxel.z);
        if (s.fuel > 0)
            out += std::format("fuel {}\n", s.fuel);
        if (s.active() && items.valid(s.brewing))
            out += std::format("brew {} {}\n", s.brewSeconds, items.info(s.brewing).name);
        for (u32 i = 0; i < kBrewSlots; ++i) {
            const ItemStack& st = s.slots[i];
            if (st.empty() || !items.valid(st.item))
                continue;
            out += std::format("slot {} {} {}\n", i, items.info(st.item).name, st.count);
        }
        out += "end\n";
    }
    return out;
}

std::vector<SavedBrewingStand> decodeBrewingStands(std::string_view text, const ItemRegistry& items,
                                                   std::vector<std::string>* warnings) {
    std::vector<SavedBrewingStand> out;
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
        if (key.empty() || key == "dcbrewing")
            continue;
        if (key == "stand") {
            ivec3 v;
            if (!parse(nextWord(rest), v.x) || !parse(nextWord(rest), v.y) || !parse(nextWord(rest), v.z)) {
                warn(lineNo, "bad stand position");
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
            warn(lineNo, "'" + std::string(key) + "' outside a stand");
            continue;
        }
        BrewingState& s = out.back().state;
        if (key == "fuel") {
            u32 fuel = 0;
            if (parse(nextWord(rest), fuel) && fuel <= 0xFFFF)
                s.fuel = static_cast<u16>(fuel);
            else
                warn(lineNo, "bad fuel");
        } else if (key == "brew") {
            f32 secs = 0.0f;
            const std::string_view secsWord = nextWord(rest);
            const std::string_view name = nextWord(rest);
            const auto item = items.find(name);
            if (parse(secsWord, secs) && secs >= 0.0f && item && *item != kNoItem) {
                s.brewSeconds = secs;
                s.brewing = *item;
            } else {
                warn(lineNo, "bad brew");
            }
        } else if (key == "slot") {
            u32 index = 0, count = 0;
            const std::string_view is = nextWord(rest);
            const std::string_view name = nextWord(rest);
            if (!parse(is, index) || index >= kBrewSlots || !parse(nextWord(rest), count) || count == 0 ||
                count > 0xFFFF) {
                warn(lineNo, "bad slot");
                continue;
            }
            const auto item = items.find(name);
            if (!item || *item == kNoItem) {
                warn(lineNo, "unknown item '" + std::string(name) + "'");
                continue;
            }
            s.slots[index] = {*item, static_cast<u16>(std::min<u32>(count, items.maxStack(*item))), 0, 0};
        } else {
            warn(lineNo, "unknown key '" + std::string(key) + "'");
        }
    }
    return out;
}

} // namespace dc::items
