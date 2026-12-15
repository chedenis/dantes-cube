#include "dc/items/player_save.hpp"

#include "dc/items/enchant.hpp"

#include <algorithm>
#include <charconv>
#include <format>
#include <string>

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

std::string encodeSavedPlayers(std::span<const SavedPlayer> players, const ItemRegistry& items) {
    std::string out = "dcplayers 1\n";
    for (const SavedPlayer& p : players) {
        out += "player " + p.name + "\n";
        if (p.hasPosition)
            out += std::format("pos {} {} {}\n", p.position.x, p.position.y, p.position.z);
        out += std::format("hotbar {}\n", p.selectedSlot);
        for (u32 i = 1; i < kEffectCount; ++i) {
            const ActiveEffect& e = p.effects.effects[i];
            if (e.active())
                out += std::format("effect {} {} {}\n", effectName(static_cast<EffectType>(i)), e.amplifier, e.seconds);
        }
        if (p.hasHunger)
            out += std::format("food {} {} {}\n", p.hunger.food, p.hunger.saturation, p.hunger.exhaustion);
        if (p.xp != 0 || p.enchantSeed != 0)
            out += std::format("xp {} {}\n", p.xp, p.enchantSeed);
        if (p.hasBed)
            out += std::format("bed {} {} {}\n", p.bed.x, p.bed.y, p.bed.z);
        for (u32 i = 0; i < kTotalSlots; ++i) { // storage, then worn armour and shield
            const ItemStack& s = p.inventory.slot(i);
            if (s.empty() || !items.valid(s.item))
                continue;
            out += std::format("slot {} {} {}", i, items.info(s.item).name, s.count);
            const std::string extras = encodeStackExtras(s);
            if (s.instance != 0 || s.wear != 0 || !extras.empty())
                out += std::format(" {}", s.instance);
            if (s.wear != 0 || !extras.empty())
                out += std::format(" {}", s.wear);
            out += extras + "\n";
        }
        out += "end\n";
    }
    return out;
}

std::vector<SavedPlayer> decodeSavedPlayers(std::string_view text, const ItemRegistry& items,
                                            std::vector<std::string>* warnings) {
    std::vector<SavedPlayer> out;
    auto warn = [&](usize line, std::string msg) {
        if (warnings)
            warnings->push_back(std::format("line {}: {}", line, msg));
    };
    SavedPlayer* cur = nullptr;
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
        if (key.empty() || key == "dcplayers")
            continue;
        if (key == "player") {
            while (!rest.empty() && rest.front() == ' ')
                rest.remove_prefix(1);
            out.push_back({});
            out.back().name = std::string(rest);
            cur = &out.back();
            continue;
        }
        if (key == "end") {
            cur = nullptr;
            continue;
        }
        if (!cur) {
            warn(lineNo, "'" + std::string(key) + "' outside a player");
            continue;
        }
        if (key == "pos") {
            vec3 p;
            if (parse(nextWord(rest), p.x) && parse(nextWord(rest), p.y) && parse(nextWord(rest), p.z)) {
                cur->position = p;
                cur->hasPosition = true;
            } else {
                warn(lineNo, "bad position");
            }
        } else if (key == "bed") {
            ivec3 b{0};
            if (parse(nextWord(rest), b.x) && parse(nextWord(rest), b.y) && parse(nextWord(rest), b.z)) {
                cur->bed = b;
                cur->hasBed = true;
            } else {
                warn(lineNo, "bad bed");
            }
        } else if (key == "hotbar") {
            u32 slot = 0;
            if (parse(nextWord(rest), slot) && slot < kHotbarSlots)
                cur->selectedSlot = static_cast<u8>(slot);
        } else if (key == "effect") {
            const std::string_view name = nextWord(rest);
            u32 amp = 0;
            f32 secs = 0.0f;
            const auto type = effectFromName(name);
            if (type && !isInstant(*type) && parse(nextWord(rest), amp) && amp <= 255 && parse(nextWord(rest), secs) &&
                secs > 0.0f) {
                ActiveEffect& e = cur->effects.effects[static_cast<u32>(*type)];
                e.amplifier = static_cast<u8>(amp);
                e.seconds = secs;
            } else {
                warn(lineNo, "bad effect");
            }
        } else if (key == "food") {
            u32 food = 0;
            f32 sat = 0.0f, ex = 0.0f;
            if (parse(nextWord(rest), food) && food <= kMaxFood && parse(nextWord(rest), sat) && sat >= 0.0f &&
                parse(nextWord(rest), ex) && ex >= 0.0f) {
                cur->hasHunger = true;
                cur->hunger.food = static_cast<u8>(food);
                cur->hunger.saturation = std::min(sat, static_cast<f32>(food));
                cur->hunger.exhaustion = std::min(ex, kExhaustionPerPoint);
            } else {
                warn(lineNo, "bad food");
            }
        } else if (key == "xp") {
            u32 xp = 0, seed = 0;
            if (parse(nextWord(rest), xp) && parse(nextWord(rest), seed)) {
                cur->xp = xp;
                cur->enchantSeed = seed;
            } else {
                warn(lineNo, "bad xp");
            }
        } else if (key == "slot") {
            u32 index = 0, count = 0, instance = 0, wear = 0;
            const std::string_view is = nextWord(rest);
            const std::string_view name = nextWord(rest);
            const std::string_view cs = nextWord(rest);
            const std::string_view inst = nextWord(rest);
            const std::string_view ws = nextWord(rest);
            if (!parse(is, index) || index >= kTotalSlots || !parse(cs, count) || count == 0 || count > 0xFFFF ||
                (!inst.empty() && !parse(inst, instance)) || (!ws.empty() && (!parse(ws, wear) || wear > 0xFFFF))) {
                warn(lineNo, "bad slot");
                continue;
            }
            const auto item = items.find(name);
            if (!item || *item == kNoItem) {
                warn(lineNo, "unknown item '" + std::string(name) + "'");
                continue;
            }
            if (isArmorSlot(index) && armorSlot(items.info(*item).armor.slot) != index) {
                warn(lineNo, "'" + std::string(name) + "' is not armour for slot " + std::to_string(index));
                continue;
            }
            if (index == kOffhandSlot && !items.info(*item).isShield()) {
                warn(lineNo, "'" + std::string(name) + "' is not a shield");
                continue;
            }
            const u32 max = instance != 0 ? 1u : items.maxStack(*item);
            ItemStack st{*item, static_cast<u16>(std::min(count, max)), instance, static_cast<u16>(wear)};
            if (!decodeStackExtras(rest, st))
                warn(lineNo, "bad enchantments");
            cur->inventory.setSlot(index, st);
        } else {
            warn(lineNo, "unknown key '" + std::string(key) + "'");
        }
    }
    return out;
}

} // namespace dc::items
