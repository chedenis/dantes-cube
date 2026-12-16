#include "chests.hpp"

#include "dc/items/enchant.hpp"

#include <charconv>
#include <format>

namespace dc::sim {
namespace {

std::vector<std::string_view> words(std::string_view s) {
    std::vector<std::string_view> out;
    usize i = 0;
    while (i < s.size()) {
        while (i < s.size() && (s[i] == ' ' || s[i] == '\t' || s[i] == '\r'))
            ++i;
        const usize start = i;
        while (i < s.size() && s[i] != ' ' && s[i] != '\t' && s[i] != '\r')
            ++i;
        if (i > start)
            out.push_back(s.substr(start, i - start));
    }
    return out;
}

template <class T> bool parse(std::string_view s, T& out) {
    const auto r = std::from_chars(s.data(), s.data() + s.size(), out);
    return r.ec == std::errc{} && r.ptr == s.data() + s.size();
}

std::optional<ivec3> firstChestNeighbour(ivec3 v, const std::function<bool(ivec3)>& isChest) {
    static constexpr ivec3 kSides[4] = {{-1, 0, 0}, {1, 0, 0}, {0, 0, -1}, {0, 0, 1}};
    for (const ivec3& d : kSides)
        if (isChest(v + d))
            return v + d;
    return std::nullopt;
}

} // namespace

std::string encodeChests(std::span<const SavedChest> chests, const items::ItemRegistry& items) {
    std::string out = "dcchests 1\n";
    for (const SavedChest& c : chests) {
        out += std::format("chest {} {} {}\n", c.voxel.x, c.voxel.y, c.voxel.z);
        for (u32 i = 0; i < kChestSlots; ++i) {
            const items::ItemStack& s = c.slots[i];
            if (s.empty() || !items.valid(s.item))
                continue;
            const std::string extras = items::encodeStackExtras(s); // " ench keen 3 rc 1" or empty
            if (s.instance != 0 || s.wear != 0 || !extras.empty())
                out += std::format("slot {} {} {} {} {}{}\n", i, items.info(s.item).name, s.count, s.instance, s.wear,
                                   extras);
            else
                out += std::format("slot {} {} {}\n", i, items.info(s.item).name, s.count);
        }
        out += "end\n";
    }
    return out;
}

std::vector<SavedChest> decodeChests(std::string_view text, const items::ItemRegistry& items,
                                     std::vector<std::string>* warnings) {
    std::vector<SavedChest> out;
    auto warn = [&](usize line, const std::string& msg) {
        if (warnings)
            warnings->push_back(std::format("line {}: {}", line, msg));
    };
    bool open = false;
    usize lineNo = 0;
    while (!text.empty()) {
        ++lineNo;
        const usize nl = text.find('\n');
        const std::string_view line = text.substr(0, nl);
        text.remove_prefix(nl == std::string_view::npos ? text.size() : nl + 1);
        const std::vector<std::string_view> w = words(line);
        if (w.empty())
            continue;
        if (lineNo == 1) {
            if (w.size() != 2 || w[0] != "dcchests" || w[1] != "1") {
                warn(lineNo, "not a dcchests 1 file");
                return out;
            }
            continue;
        }
        if (w[0] == "chest") {
            SavedChest c;
            if (w.size() != 4 || !parse(w[1], c.voxel.x) || !parse(w[2], c.voxel.y) || !parse(w[3], c.voxel.z)) {
                warn(lineNo, "bad chest line");
                open = false;
                continue;
            }
            out.push_back(c);
            open = true;
        } else if (w[0] == "slot" && open) {
            u32 index = 0, count = 0, instance = 0, wear = 0;
            const bool extra = w.size() >= 6;
            if ((w.size() != 4 && !extra) || !parse(w[1], index) || index >= kChestSlots || !parse(w[3], count) ||
                count == 0 || count > 0xFFFF || (extra && (!parse(w[4], instance) || !parse(w[5], wear) || wear > 0xFFFF))) {
                warn(lineNo, "bad slot line");
                continue;
            }
            const std::optional<items::ItemId> item = items.find(w[2]);
            if (!item || *item == items::kNoItem) {
                warn(lineNo, "unknown item '" + std::string(w[2]) + "'");
                continue;
            }
            items::ItemStack st{*item, static_cast<u16>(count), instance, static_cast<u16>(wear)};
            if (w.size() > 6) { // enchantments and prior work (dc/items/enchant.hpp)
                std::string rest;
                for (usize k = 6; k < w.size(); ++k)
                    rest += " " + std::string(w[k]);
                if (!items::decodeStackExtras(rest, st))
                    warn(lineNo, "bad enchantments");
            }
            out.back().slots[index] = st;
        } else if (w[0] == "end") {
            open = false;
        } else {
            warn(lineNo, "unexpected '" + std::string(w[0]) + "'");
        }
    }
    return out;
}

std::optional<ivec3> chestPartner(ivec3 voxel, const std::function<bool(ivec3)>& isChest) {
    const std::optional<ivec3> n = firstChestNeighbour(voxel, isChest);
    if (!n)
        return std::nullopt;
    const std::optional<ivec3> back = firstChestNeighbour(*n, isChest);
    if (!back || *back != voxel)
        return std::nullopt;
    return n;
}

std::string encodeDropped(std::span<const SavedDropped> dropped, const items::ItemRegistry& registry) {
    std::string out = "dcdropped 1\n";
    for (const SavedDropped& d : dropped) {
        const items::ItemStack& s = d.stack;
        if (s.empty() || !registry.valid(s.item))
            continue;
        out += std::format("item {:.3f} {:.3f} {:.3f} {} {} {}", d.position.x, d.position.y, d.position.z, d.ticksLeft,
                           registry.info(s.item).name, s.count);
        const std::string extras = items::encodeStackExtras(s);
        if (s.instance != 0 || s.wear != 0 || !extras.empty())
            out += std::format(" {} {}{}", s.instance, s.wear, extras);
        out += "\n";
    }
    return out;
}

std::vector<SavedDropped> decodeDropped(std::string_view text, const items::ItemRegistry& registry,
                                        std::vector<std::string>* warnings) {
    std::vector<SavedDropped> out;
    auto warn = [&](usize line, const std::string& msg) {
        if (warnings)
            warnings->push_back(std::format("line {}: {}", line, msg));
    };
    usize lineNo = 0;
    while (!text.empty()) {
        ++lineNo;
        const usize nl = text.find('\n');
        const std::string_view line = text.substr(0, nl);
        text.remove_prefix(nl == std::string_view::npos ? text.size() : nl + 1);
        const std::vector<std::string_view> w = words(line);
        if (w.empty())
            continue;
        if (lineNo == 1) {
            if (w.size() != 2 || w[0] != "dcdropped" || w[1] != "1") {
                warn(lineNo, "not a dcdropped 1 file");
                return out;
            }
            continue;
        }
        SavedDropped d;
        u32 count = 0, instance = 0, wear = 0;
        const bool extra = w.size() >= 9;
        if (w[0] != "item" || (w.size() != 7 && !extra) || !parse(w[1], d.position.x) || !parse(w[2], d.position.y) ||
            !parse(w[3], d.position.z) || !parse(w[4], d.ticksLeft) || !parse(w[6], count) || count == 0 ||
            count > 0xFFFF || (extra && (!parse(w[7], instance) || !parse(w[8], wear) || wear > 0xFFFF))) {
            warn(lineNo, "bad item line");
            continue;
        }
        const std::optional<items::ItemId> item = registry.find(w[5]);
        if (!item || *item == items::kNoItem) {
            warn(lineNo, "unknown item '" + std::string(w[5]) + "'");
            continue;
        }
        d.stack = items::ItemStack{*item, static_cast<u16>(count), instance, static_cast<u16>(wear)};
        if (w.size() > 9) {
            std::string rest;
            for (usize k = 9; k < w.size(); ++k)
                rest += " " + std::string(w[k]);
            if (!items::decodeStackExtras(rest, d.stack))
                warn(lineNo, "bad enchantments");
        }
        out.push_back(d);
    }
    return out;
}

} // namespace dc::sim
