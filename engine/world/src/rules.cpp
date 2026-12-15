#include "dc/world/rules.hpp"

#include <algorithm>
#include <array>
#include <charconv>

namespace dc::world {
namespace {

char lower(char c) { return (c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c; }

bool equalsNoCase(std::string_view a, std::string_view b) {
    if (a.size() != b.size())
        return false;
    for (usize i = 0; i < a.size(); ++i)
        if (lower(a[i]) != lower(b[i]))
            return false;
    return true;
}

std::optional<bool> parseBool(std::string_view v) {
    if (equalsNoCase(v, "true") || equalsNoCase(v, "on") || v == "1" || equalsNoCase(v, "yes"))
        return true;
    if (equalsNoCase(v, "false") || equalsNoCase(v, "off") || v == "0" || equalsNoCase(v, "no"))
        return false;
    return std::nullopt;
}

std::optional<i32> parseInt(std::string_view v) {
    i32 out = 0;
    const char* end = v.data() + v.size();
    const auto [ptr, ec] = std::from_chars(v.data(), end, out);
    if (ec != std::errc{} || ptr != end)
        return std::nullopt;
    return out;
}

struct BoolRule {
    std::string_view name;
    bool GameRules::*field;
};
struct IntRule {
    std::string_view name;
    i32 GameRules::*field;
    i32 min;
    i32 max;
};

constexpr std::array kBoolRules{
    BoolRule{"keepInventory", &GameRules::keepInventory},
    BoolRule{"doMobSpawning", &GameRules::doMobSpawning},
    BoolRule{"mobLoot", &GameRules::mobLoot},
    BoolRule{"doTileDrops", &GameRules::doTileDrops},
    BoolRule{"fallDamage", &GameRules::fallDamage},
    BoolRule{"drowningDamage", &GameRules::drowningDamage},
    BoolRule{"fireDamage", &GameRules::fireDamage},
    BoolRule{"naturalRegeneration", &GameRules::naturalRegeneration},
    BoolRule{"doDaylightCycle", &GameRules::doDaylightCycle},
    BoolRule{"pvp", &GameRules::pvp},
    BoolRule{"announceAdvancements", &GameRules::announceAdvancements},
};
constexpr std::array kIntRules{
    IntRule{"randomTickSpeed", &GameRules::randomTickSpeed, 0, 1000},
};

constexpr std::array<std::string_view, kBoolRules.size() + kIntRules.size()> kNames = [] {
    std::array<std::string_view, kBoolRules.size() + kIntRules.size()> n{};
    usize i = 0;
    for (const BoolRule& r : kBoolRules)
        n[i++] = r.name;
    for (const IntRule& r : kIntRules)
        n[i++] = r.name;
    return n;
}();

} // namespace

std::string_view difficultyName(Difficulty d) {
    switch (d) {
    case Difficulty::Peaceful: return "peaceful";
    case Difficulty::Easy: return "easy";
    case Difficulty::Normal: return "normal";
    case Difficulty::Hard: return "hard";
    }
    return "normal";
}

std::optional<Difficulty> parseDifficulty(std::string_view text) {
    for (u32 i = 0; i < kDifficultyCount; ++i) {
        const Difficulty d = static_cast<Difficulty>(i);
        const std::string_view name = difficultyName(d);
        if (equalsNoCase(text, name) || (text.size() == 1 && lower(text[0]) == name[0]) ||
            (text.size() == 1 && text[0] == static_cast<char>('0' + i)))
            return d;
    }
    return std::nullopt;
}

std::string_view gameModeName(GameMode m) {
    switch (m) {
    case GameMode::Survival: return "survival";
    case GameMode::Creative: return "creative";
    case GameMode::Spectator: return "spectator";
    }
    return "survival";
}

std::optional<GameMode> parseGameMode(std::string_view text) {
    for (u32 i = 0; i < kGameModeCount; ++i) {
        const GameMode m = static_cast<GameMode>(i);
        if (equalsNoCase(text, gameModeName(m)) || (text.size() == 1 && text[0] == static_cast<char>('0' + i)))
            return m;
    }
    if (equalsNoCase(text, "s"))
        return GameMode::Survival;
    if (equalsNoCase(text, "c"))
        return GameMode::Creative;
    if (equalsNoCase(text, "sp"))
        return GameMode::Spectator;
    return std::nullopt;
}

bool canBeHurt(GameMode m) { return m == GameMode::Survival; }

bool touchesWorld(GameMode m) { return m != GameMode::Spectator; }

u16 monsterDamage(Difficulty d, u16 base) {
    switch (d) {
    case Difficulty::Peaceful: return 0;
    case Difficulty::Easy: return std::min<u16>(base, static_cast<u16>(base / 2 + 1));
    case Difficulty::Normal: return base;
    case Difficulty::Hard: return static_cast<u16>(std::min<u32>(65535u, static_cast<u32>(base) * 3u / 2u));
    }
    return base;
}

bool monstersAllowed(Difficulty d) { return d != Difficulty::Peaceful; }

f32 hungerDrainScale(Difficulty d) { return d == Difficulty::Peaceful ? 0.0f : 1.0f; }

u16 starvationFloor(Difficulty d) {
    switch (d) {
    case Difficulty::Peaceful: return 20;
    case Difficulty::Easy: return 10;
    case Difficulty::Normal: return 1;
    case Difficulty::Hard: return 0;
    }
    return 1;
}

std::span<const std::string_view> gameRuleNames() { return kNames; }

std::optional<std::string> gameRuleValue(const GameRules& rules, std::string_view name) {
    for (const BoolRule& r : kBoolRules)
        if (equalsNoCase(name, r.name))
            return std::string(rules.*r.field ? "true" : "false");
    for (const IntRule& r : kIntRules)
        if (equalsNoCase(name, r.name))
            return std::to_string(rules.*r.field);
    return std::nullopt;
}

bool setGameRule(GameRules& rules, std::string_view name, std::string_view value) {
    for (const BoolRule& r : kBoolRules)
        if (equalsNoCase(name, r.name)) {
            const std::optional<bool> b = parseBool(value);
            if (!b)
                return false;
            rules.*r.field = *b;
            return true;
        }
    for (const IntRule& r : kIntRules)
        if (equalsNoCase(name, r.name)) {
            const std::optional<i32> n = parseInt(value);
            if (!n || *n < r.min || *n > r.max)
                return false;
            rules.*r.field = *n;
            return true;
        }
    return false;
}

} // namespace dc::world
