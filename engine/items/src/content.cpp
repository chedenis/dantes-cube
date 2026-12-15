// Content file parser and the "every block is obtainable" analysis.
//
// The format is line based (docs/crafting.md):
//
//     # comment
//     [item stick]            kind = material, max_stack = 64, tags = fuel wood
//     [drop grass]            item = dirt         (or "item = none")
//     [natural]               blocks = stone dirt grass ...
//     [unobtainable]          blocks = lava
//     [recipe oak_planks]     in = oak_log        out = 4 oak_planks   station = workbench
//     [item iron_sword]       weapon = sword, damage = 5-7, cooldown = 0.6, reach = 3,
//                             knockback = 4, arc = 0, ammo = arrow (bows)
//     [loot chicken]          drop = feather 1-2 50%     (item, count or range, chance)
//     [item stone_pickaxe]    kind = tool, tool = pickaxe, tier = stone, speed = 4, durability = 131
//     [mining pickaxe]        hand = ..., wood = stone ..., iron = gold_ore ...  (blocks per min tier)
//     [till]                  dirt = farmland     (what a hoe makes of a block)
//     [item bread]            kind = consumable, food = 5 0.6 (points, saturation), eat_seconds = 1.6,
//                             always_edible = true, leftover = bowl (given back after eating)
//     [fuel]                  coal charcoal = 8, tag:wood = 0.5  (smelts per item, or per tagged item)
//     [exploration]           map = map, compass = compass, clock = clock, spyglass = spyglass
//     [item wheat_seeds]      block = wheat_crop  (a non-block item that plants or places a block)
//     [item iron_sword]       enchantability = 14, repair = iron_ingot (or tag:planks)
//     [enchanting]            table = enchanting_table, fuel = azurite, bookshelf = bookshelf,
//                             anvil = anvil, grindstone = grindstone, smithing = smithing_table,
//                             book = book, enchanted_book = enchanted_book
//     [drop coal_ore] xp = 0-2   [loot shade] xp = 5   [recipe x] xp = 0.7 (furnace output)
//
// A name that is not registered (a block another branch adds later) skips
// that entry with a warning, so content and blocks can land in any order.

#include "dc/items/content.hpp"
#include "dc/items/enchant.hpp"

#include <algorithm>
#include <charconv>
#include <optional>
#include <unordered_set>

#include "dc/core/file.hpp"
#include "dc/core/hash.hpp"

namespace dc::items {

RecipeId RecipeBook::add(Recipe recipe) {
    if (recipe.name.empty() || find(recipe.name) != kNoRecipe || m_recipes.size() >= kNoRecipe)
        return kNoRecipe;
    m_recipes.push_back(std::move(recipe));
    return static_cast<RecipeId>(m_recipes.size() - 1);
}

RecipeId RecipeBook::find(std::string_view name) const {
    for (usize i = 0; i < m_recipes.size(); ++i)
        if (m_recipes[i].name == name)
            return static_cast<RecipeId>(i);
    return kNoRecipe;
}

std::vector<RecipeId> RecipeBook::producing(ItemId item) const {
    std::vector<RecipeId> out;
    for (usize i = 0; i < m_recipes.size(); ++i)
        if (m_recipes[i].output.item == item)
            out.push_back(static_cast<RecipeId>(i));
    return out;
}

namespace {

std::string_view trim(std::string_view s) {
    const auto ws = [](char c) { return c == ' ' || c == '\t' || c == '\r'; };
    while (!s.empty() && ws(s.front()))
        s.remove_prefix(1);
    while (!s.empty() && ws(s.back()))
        s.remove_suffix(1);
    return s;
}

std::vector<std::string_view> split(std::string_view s, char sep) {
    std::vector<std::string_view> out;
    while (true) {
        const usize at = s.find(sep);
        const std::string_view part = trim(s.substr(0, at));
        if (!part.empty())
            out.push_back(part);
        if (at == std::string_view::npos)
            break;
        s.remove_prefix(at + 1);
    }
    return out;
}

std::vector<std::string_view> words(std::string_view s) {
    std::vector<std::string_view> out;
    for (std::string_view part : split(s, ' '))
        for (std::string_view w : split(part, '\t'))
            out.push_back(w);
    return out;
}

std::optional<u32> parseCount(std::string_view s) {
    u32 v = 0;
    auto [p, ec] = std::from_chars(s.data(), s.data() + s.size(), v);
    if (ec != std::errc{} || p != s.data() + s.size())
        return std::nullopt;
    return v;
}

// "4 oak_planks" or "oak_planks" -> (count, name).
std::optional<std::pair<u32, std::string_view>> parseStackText(std::string_view s) {
    const std::vector<std::string_view> w = words(s);
    if (w.size() == 1)
        return std::pair<u32, std::string_view>{1, w[0]};
    if (w.size() == 2)
        if (auto n = parseCount(w[0]); n && *n > 0 && *n <= 0xFFFF)
            return std::pair<u32, std::string_view>{*n, w[1]};
    return std::nullopt;
}

std::optional<f32> parseFloat(std::string_view s) {
    f32 v = 0.0f;
    auto [p, ec] = std::from_chars(s.data(), s.data() + s.size(), v);
    if (ec != std::errc{} || p != s.data() + s.size())
        return std::nullopt;
    return v;
}

// "3" or "2-5" -> (min, max).
std::optional<std::pair<u32, u32>> parseRange(std::string_view s) {
    const usize dash = s.find('-');
    if (dash == std::string_view::npos) {
        auto n = parseCount(s);
        if (!n)
            return std::nullopt;
        return std::pair<u32, u32>{*n, *n};
    }
    auto a = parseCount(s.substr(0, dash));
    auto b = parseCount(s.substr(dash + 1));
    if (!a || !b || *b < *a)
        return std::nullopt;
    return std::pair<u32, u32>{*a, *b};
}

std::optional<WeaponClass> parseWeapon(std::string_view s) {
    if (s == "sword") return WeaponClass::Sword;
    if (s == "axe") return WeaponClass::Axe;
    if (s == "club") return WeaponClass::Club;
    if (s == "bow") return WeaponClass::Bow;
    return std::nullopt;
}

std::optional<ItemKind> parseKind(std::string_view s) {
    if (s == "block") return ItemKind::Block;
    if (s == "material") return ItemKind::Material;
    if (s == "tool") return ItemKind::Tool;
    if (s == "weapon") return ItemKind::Weapon;
    if (s == "armor") return ItemKind::Armor;
    if (s == "consumable") return ItemKind::Consumable;
    if (s == "shield") return ItemKind::Shield;
    return std::nullopt;
}

std::optional<ToolType> parseTool(std::string_view s) {
    if (s == "none") return ToolType::None;
    if (s == "pickaxe") return ToolType::Pickaxe;
    if (s == "shovel") return ToolType::Shovel;
    if (s == "axe") return ToolType::Axe;
    if (s == "hoe") return ToolType::Hoe;
    if (s == "shears") return ToolType::Shears;
    return std::nullopt;
}

// Tier names; "hand" (-1) only appears as a [mining] key.
std::optional<i32> parseTier(std::string_view s) {
    if (s == "hand") return -1;
    if (s == "wood") return kTierWood;
    if (s == "stone") return kTierStone;
    if (s == "iron") return kTierIron;
    if (s == "garnet") return kTierGarnet;
    if (s == "hellfire") return kTierHellfire;
    if (auto n = parseCount(s); n && *n <= 15) return static_cast<i32>(*n);
    return std::nullopt;
}

struct Section {
    enum class Kind { None, Item, Drop, Natural, Unobtainable, Recipe, Loot, Mining, Till, Fuel, Storage, Beds, Buckets, Brew, Brewing, Profession, Enchanting, Exploration } kind = Kind::None;
    std::string name;
    usize line = 0;
    std::vector<std::pair<std::string, std::string>> keys;
};

class Loader {
public:
    Loader(const world::BlockRegistry& blocks, Content& out, const BlockFamilyFn& family, ContentLoadResult& r)
        : m_blocks(blocks), m_out(out), m_family(family), m_r(r) {}

    void registerBlockItems() {
        m_out.blockFamily.resize(m_blocks.size());
        for (usize i = 0; i < m_blocks.size(); ++i) {
            const auto id = static_cast<world::BlockId>(i);
            m_out.blockFamily[i] = m_family ? m_family(id) : id;
        }
        for (usize i = 1; i < m_blocks.size(); ++i) {
            const auto id = static_cast<world::BlockId>(i);
            if (m_family && m_family(id) != id)
                continue; // variants are held and dropped as their family block
            ItemDesc d;
            d.name = m_blocks.info(id).name;
            d.kind = ItemKind::Block;
            d.block = id;
            m_out.items.add(std::move(d));
        }
    }

    void run(std::string_view text) {
        Section cur;
        usize lineNo = 0;
        while (!text.empty()) {
            ++lineNo;
            const usize nl = text.find('\n');
            std::string_view line = text.substr(0, nl);
            text.remove_prefix(nl == std::string_view::npos ? text.size() : nl + 1);
            if (const usize hash = line.find('#'); hash != std::string_view::npos)
                line = line.substr(0, hash);
            line = trim(line);
            if (line.empty())
                continue;
            if (line.front() == '[') {
                finish(cur);
                cur = {};
                cur.line = lineNo;
                if (line.back() != ']') {
                    error(lineNo, "unterminated section header");
                    continue;
                }
                const std::vector<std::string_view> w = words(line.substr(1, line.size() - 2));
                if (w.empty()) {
                    error(lineNo, "empty section header");
                    continue;
                }
                using K = Section::Kind;
                const std::string_view kind = w[0];
                const bool named =
                    kind == "item" || kind == "drop" || kind == "recipe" || kind == "loot" || kind == "mining" ||
                    kind == "profession";
                if (named != (w.size() == 2) || w.size() > 2) {
                    error(lineNo, "section '" + std::string(kind) + (named ? "' needs one name" : "' takes no name"));
                    continue;
                }
                cur.kind = kind == "item" ? K::Item
                    : kind == "drop" ? K::Drop
                    : kind == "recipe" ? K::Recipe
                    : kind == "loot" ? K::Loot
                    : kind == "natural" ? K::Natural
                    : kind == "unobtainable" ? K::Unobtainable
                    : kind == "mining" ? K::Mining
                    : kind == "till" ? K::Till
                    : kind == "fuel" ? K::Fuel
                    : kind == "brew" ? K::Brew
                    : kind == "brewing" ? K::Brewing
                    : kind == "profession" ? K::Profession
                    : kind == "storage" ? K::Storage
                    : kind == "beds" ? K::Beds
                    : kind == "buckets" ? K::Buckets
                    : kind == "exploration" ? K::Exploration
                    : kind == "enchanting" ? K::Enchanting
                    : K::None;
                if (cur.kind == K::None)
                    error(lineNo, "unknown section '" + std::string(kind) + "'");
                if (named)
                    cur.name = std::string(w[1]);
                continue;
            }
            const usize eq = line.find('=');
            if (eq == std::string_view::npos) {
                error(lineNo, "expected 'key = value'");
                continue;
            }
            if (cur.kind == Section::Kind::None) {
                error(lineNo, "key outside a section");
                continue;
            }
            cur.keys.emplace_back(std::string(trim(line.substr(0, eq))), std::string(trim(line.substr(eq + 1))));
        }
        finish(cur);
    }

    // Recipes and drops refer to items that may be defined later in the file.
    void resolveDeferred() {
        for (const Section& s : m_deferred) {
            if (s.kind == Section::Kind::Drop)
                drop(s);
            else if (s.kind == Section::Kind::Loot)
                loot(s);
            else if (s.kind == Section::Kind::Fuel)
                fuel(s);
            else if (s.kind == Section::Kind::Enchanting)
                enchantingItems(s);
            else if (s.kind == Section::Kind::Brew)
                brew(s);
            else if (s.kind == Section::Kind::Brewing)
                brewing(s);
            else if (s.kind == Section::Kind::Buckets)
                buckets(s);
            else if (s.kind == Section::Kind::Exploration)
                exploration(s);
            else if (s.kind == Section::Kind::Profession)
                profession(s);
            else
                recipe(s);
        }
        // Repair materials may be items defined after the gear.
        for (const PendingRepair& pr : m_repairs) {
            std::vector<ItemId> ids;
            for (std::string_view name : words(pr.names)) {
                if (name.starts_with("tag:")) {
                    const std::string_view tag = name.substr(4);
                    for (usize i = 1; i < m_out.items.size(); ++i)
                        if (m_out.items.info(static_cast<ItemId>(i)).hasTag(tag))
                            ids.push_back(static_cast<ItemId>(i));
                    continue;
                }
                auto id = m_out.items.find(name);
                if (!id || *id == kNoItem)
                    warn(pr.line, "unknown repair item '" + std::string(name) + "'");
                else
                    ids.push_back(*id);
            }
            const_cast<ItemDesc&>(m_out.items.info(pr.item)).repairWith = std::move(ids);
        }
    }

private:
    void error(usize line, const std::string& msg) { m_r.errors.push_back("line " + std::to_string(line) + ": " + msg); }
    void warn(usize line, const std::string& msg) { m_r.warnings.push_back("line " + std::to_string(line) + ": " + msg); }

    std::optional<world::BlockId> block(std::string_view name, usize line) {
        auto id = m_blocks.find(name);
        if (!id)
            warn(line, "unknown block '" + std::string(name) + "'");
        return id;
    }

    std::optional<ItemStack> stack(std::string_view text, usize line) {
        auto parsed = parseStackText(text);
        if (!parsed) {
            error(line, "bad item stack '" + std::string(text) + "'");
            return std::nullopt;
        }
        auto item = m_out.items.find(parsed->second);
        if (!item || *item == kNoItem) {
            warn(line, "unknown item '" + std::string(parsed->second) + "'");
            return std::nullopt;
        }
        return ItemStack{*item, static_cast<u16>(parsed->first), 0};
    }

    void finish(const Section& s) {
        using K = Section::Kind;
        switch (s.kind) {
        case K::None: break;
        case K::Item: item(s); break;
        case K::Drop:
        case K::Loot:
        case K::Recipe:
        case K::Fuel:
        case K::Brew:
        case K::Brewing: m_deferred.push_back(s); break;
        case K::Buckets:
        case K::Exploration: m_deferred.push_back(s); break;
        case K::Enchanting:
            enchantingBlocks(s);
            m_deferred.push_back(s);
            break;
        case K::Storage:
        case K::Beds:
            for (const auto& [k, v] : s.keys) {
                std::vector<world::BlockId>* list = s.kind == K::Beds ? (k == "blocks" ? &m_out.beds : nullptr)
                                                    : k == "chests"   ? &m_out.chests
                                                    : k == "barrels"  ? &m_out.barrels
                                                                      : nullptr;
                if (!list) {
                    error(s.line, "unknown key '" + k + "'");
                    continue;
                }
                for (std::string_view name : words(v))
                    if (auto id = block(name, s.line))
                        list->push_back(m_out.familyOf(*id));
            }
            break;
        case K::Profession: m_deferred.push_back(s); break;
        case K::Mining: mining(s); break;
        case K::Till:
            for (const auto& [k, v] : s.keys) {
                auto from = block(k, s.line);
                auto to = block(v, s.line);
                if (from && to)
                    m_out.tilling.emplace_back(*from, *to);
            }
            break;
        case K::Natural:
        case K::Unobtainable:
            for (const auto& [k, v] : s.keys) {
                if (k != "blocks") {
                    error(s.line, "unknown key '" + k + "'");
                    continue;
                }
                for (std::string_view name : words(v))
                    if (auto id = block(name, s.line))
                        (s.kind == K::Natural ? m_out.natural : m_out.unobtainable).push_back(*id);
            }
            break;
        }
    }

    // [enchanting]: station blocks now (recipes check the smithing table),
    // items once every item is defined.
    void enchantingBlocks(const Section& s) {
        for (const auto& [k, v] : s.keys) {
            world::BlockId* target = k == "table"        ? &m_out.enchantingTableBlock
                                     : k == "bookshelf"  ? &m_out.bookshelfBlock
                                     : k == "anvil"      ? &m_out.anvilBlock
                                     : k == "grindstone" ? &m_out.grindstoneBlock
                                     : k == "smithing"   ? &m_out.smithingBlock
                                                         : nullptr;
            if (!target) {
                if (k != "fuel" && k != "book" && k != "enchanted_book")
                    error(s.line, "unknown enchanting key '" + k + "'");
                continue;
            }
            if (auto b = block(v, s.line))
                *target = m_out.familyOf(*b);
        }
    }

    void enchantingItems(const Section& s) {
        for (const auto& [k, v] : s.keys) {
            ItemId* target = k == "fuel" ? &m_out.enchantFuel
                             : k == "book" ? &m_out.book
                             : k == "enchanted_book" ? &m_out.enchantedBook
                                                     : nullptr;
            if (!target)
                continue;
            auto id = m_out.items.find(v);
            if (!id || *id == kNoItem)
                warn(s.line, "unknown item '" + v + "'");
            else
                *target = *id;
        }
    }

    void item(const Section& s) {
        ItemDesc d;
        d.name = s.name;
        std::string repair;
        for (const auto& [k, v] : s.keys) {
            if (k == "kind") {
                auto kind = parseKind(v);
                if (!kind || *kind == ItemKind::Block) {
                    error(s.line, "bad item kind '" + v + "' (block items come from the block registry)");
                    return;
                }
                d.kind = *kind;
            } else if (k == "max_stack") {
                auto n = parseCount(v);
                if (!n || *n == 0 || *n > 0xFFFF) {
                    error(s.line, "bad max_stack '" + v + "'");
                    return;
                }
                d.maxStack = static_cast<u16>(*n);
            } else if (k == "tags") {
                for (std::string_view t : words(v))
                    d.tags.emplace_back(t);
            } else if (k == "display") {
                d.displayName = v;
            } else if (k == "weapon") {
                auto w = parseWeapon(v);
                if (!w) {
                    error(s.line, "bad weapon '" + v + "' (sword, axe, club or bow)");
                    return;
                }
                d.weapon.type = *w;
            } else if (k == "damage") {
                auto r = parseRange(v);
                if (!r || r->first == 0 || r->second > 0xFFFF) {
                    error(s.line, "bad damage '" + v + "'");
                    return;
                }
                d.weapon.damageMin = static_cast<u16>(r->first);
                d.weapon.damageMax = static_cast<u16>(r->second);
            } else if (k == "cooldown" || k == "reach" || k == "knockback" || k == "arc") {
                auto f = parseFloat(v);
                if (!f || *f < 0.0f) {
                    error(s.line, "bad " + k + " '" + v + "'");
                    return;
                }
                (k == "cooldown" ? d.weapon.cooldown
                 : k == "reach"  ? d.weapon.reach
                 : k == "knockback" ? d.weapon.knockback
                                    : d.weapon.arc) = *f;
            } else if (k == "ammo") {
                auto a = m_out.items.find(v); // ammunition is defined before the bow
                if (!a) {
                    warn(s.line, "unknown ammo '" + v + "' (define it before the bow)");
                    return;
                }
                d.weapon.ammo = *a;
            } else if (k == "tool") {
                auto t = parseTool(v);
                if (!t) {
                    error(s.line, "bad tool '" + v + "'");
                    return;
                }
                d.tool.type = *t;
            } else if (k == "tier") {
                auto t = parseTier(v);
                if (!t || *t < 0) {
                    error(s.line, "bad tier '" + v + "'");
                    return;
                }
                d.tool.tier = static_cast<u8>(*t);
            } else if (k == "speed") {
                auto f = parseFloat(v);
                if (!f || !(*f > 0.0f)) {
                    error(s.line, "bad speed '" + v + "'");
                    return;
                }
                d.tool.speed = *f;
            } else if (k == "armor") {
                const ArmorSlot slot = v == "head"    ? ArmorSlot::Head
                                       : v == "chest" ? ArmorSlot::Chest
                                       : v == "legs"  ? ArmorSlot::Legs
                                       : v == "feet"  ? ArmorSlot::Feet
                                                      : ArmorSlot::None;
                if (slot == ArmorSlot::None) {
                    error(s.line, "bad armor slot '" + v + "' (head, chest, legs or feet)");
                    return;
                }
                d.armor.slot = slot;
            } else if (k == "defense" || k == "toughness") {
                auto n = parseCount(v);
                if (!n || *n > 0xFF) {
                    error(s.line, "bad " + k + " '" + v + "'");
                    return;
                }
                (k == "defense" ? d.armor.defense : d.armor.toughness) = static_cast<u8>(*n);
            } else if (k == "fire_protection") {
                auto f = parseFloat(v);
                if (!f || *f < 0.0f || *f > 1.0f) {
                    error(s.line, "bad fire_protection '" + v + "'");
                    return;
                }
                d.armor.fireProtection = *f;
            } else if (k == "durability") {
                auto n = parseCount(v);
                if (!n || *n > 0xFFFF) {
                    error(s.line, "bad durability '" + v + "'");
                    return;
                }
                d.durability = static_cast<u16>(*n);
            } else if (k == "effect") {
                // effect = <name> <amplifier> <seconds> [chance%]
                const std::vector<std::string_view> w = words(v);
                EffectGrant g;
                auto type = w.empty() ? std::nullopt : effectFromName(w[0]);
                auto amp = w.size() >= 2 ? parseCount(w[1]) : std::nullopt;
                auto secs = w.size() >= 3 ? parseFloat(w[2]) : std::optional<f32>(0.0f);
                if (!type || (w.size() >= 2 && (!amp || *amp > 255)) || !secs || *secs < 0.0f || w.size() > 4 ||
                    (!isInstant(*type) && !(*secs > 0.0f))) {
                    error(s.line, "bad effect '" + v + "' (name amplifier seconds [chance%])");
                    return;
                }
                g.type = *type;
                g.amplifier = static_cast<u8>(amp.value_or(0));
                g.seconds = isInstant(*type) ? 0.0f : *secs;
                if (w.size() == 4) {
                    auto pct = w[3].ends_with('%') ? parseFloat(w[3].substr(0, w[3].size() - 1)) : std::nullopt;
                    if (!pct || *pct < 0.0f || *pct > 100.0f) {
                        error(s.line, "bad effect chance '" + std::string(w[3]) + "'");
                        return;
                    }
                    g.chance = *pct / 100.0f;
                }
                d.effects.push_back(g);
            } else if (k == "drink") {
                auto f = parseFloat(v);
                if (!f || !(*f > 0.0f)) {
                    error(s.line, "bad drink seconds '" + v + "'");
                    return;
                }
                d.drink.seconds = *f;
            } else if (k == "splash" || k == "clears_effects") {
                if (v != "true" && v != "false") {
                    error(s.line, "bad " + k + " '" + v + "' (true or false)");
                    return;
                }
                (k == "splash" ? d.drink.splash : d.drink.clearsEffects) = v == "true";
            } else if (k == "empty") {
                auto e = m_out.items.find(v); // the empty container is defined before the drink
                if (!e || *e == kNoItem) {
                    warn(s.line, "unknown empty item '" + v + "' (define it before the drink)");
                } else {
                    d.drink.leftover = *e;
                }
            } else if (k == "shield") {
                // shield = <raise seconds> [arc degrees] [disable seconds]
                const std::vector<std::string_view> w = words(v);
                std::optional<f32> f[3] = {std::nullopt, 180.0f, 5.0f};
                for (usize i = 0; i < w.size() && i < 3; ++i)
                    f[i] = parseFloat(w[i]);
                if (w.empty() || w.size() > 3 || !f[0] || !(*f[0] > 0.0f) || !f[1] || *f[1] <= 0.0f || *f[1] > 360.0f ||
                    !f[2] || *f[2] < 0.0f) {
                    error(s.line, "bad shield '" + v + "' (raise seconds [arc] [disable seconds])");
                    return;
                }
                d.shield.raiseSeconds = *f[0];
                d.shield.arc = *f[1];
                d.shield.disableSeconds = *f[2];
            } else if (k == "block") {
                // Planted or placed as this block (seeds plant their crop).
                if (auto b = block(v, s.line))
                    d.block = *b;
            } else if (k == "food") {
                // food = <points> <saturation modifier>
                const std::vector<std::string_view> w = words(v);
                auto pts = w.size() == 2 ? parseCount(w[0]) : std::nullopt;
                auto sat = w.size() == 2 ? parseFloat(w[1]) : std::nullopt;
                if (!pts || *pts == 0 || *pts > 20 || !sat || *sat < 0.0f) {
                    error(s.line, "bad food '" + v + "' (points 1..20, then saturation)");
                    return;
                }
                d.food.points = static_cast<u8>(*pts);
                d.food.saturation = *sat;
            } else if (k == "eat_seconds") {
                auto f = parseFloat(v);
                if (!f || !(*f > 0.0f)) {
                    error(s.line, "bad eat_seconds '" + v + "'");
                    return;
                }
                d.food.eatSeconds = *f;
            } else if (k == "always_edible") {
                d.food.alwaysEdible = v == "true" || v == "yes";
            } else if (k == "leftover") {
                auto l = m_out.items.find(v); // like ammo: define the leftover (bowl) first
                if (!l || *l == kNoItem) {
                    warn(s.line, "unknown leftover '" + v + "' (define it before the food)");
                } else {
                    d.food.leftover = *l;
                }
            } else if (k == "enchantability") {
                auto n = parseCount(v);
                if (!n || *n > 0xFF) {
                    error(s.line, "bad enchantability '" + v + "'");
                    return;
                }
                d.enchantability = static_cast<u8>(*n);
            } else if (k == "repair") {
                repair = v;
            } else {
                error(s.line, "unknown item key '" + k + "'");
                return;
            }
        }
        if (d.durability > 0)
            d.maxStack = 1; // worn items never stack
        if (d.food.points == 0 && (d.food.alwaysEdible || d.food.leftover != kNoItem)) {
            error(s.line, "item '" + s.name + "' has food options but no food = points");
            return;
        }
        const ItemId id = m_out.items.add(std::move(d));
        if (id == kNoItem)
            error(s.line, "duplicate item '" + s.name + "'");
        else if (!repair.empty())
            m_repairs.push_back({id, repair, s.line});
    }

    // [mining pickaxe]  hand = ...  wood = ...  iron = ...: the blocks this
    // tool is right for, keyed by the lowest tier that harvests them.
    void mining(const Section& s) {
        auto tool = parseTool(s.name);
        if (!tool || *tool == ToolType::None) {
            error(s.line, "bad mining tool '" + s.name + "'");
            return;
        }
        m_out.mining.resize(m_blocks.size());
        for (const auto& [k, v] : s.keys) {
            auto tier = parseTier(k);
            if (!tier) {
                error(s.line, "bad mining tier '" + k + "'");
                continue;
            }
            for (std::string_view name : words(v))
                if (auto id = block(name, s.line)) {
                    const world::BlockId f = m_out.familyOf(*id);
                    if (m_out.mining[f].tool != ToolType::None)
                        warn(s.line, "block '" + std::string(name) + "' already has a mining rule");
                    m_out.mining[f] = {*tool, static_cast<i8>(*tier)};
                }
        }
    }

    void drop(const Section& s) {
        auto b = block(s.name, s.line);
        if (!b)
            return;
        const world::BlockId f = m_out.familyOf(*b);
        if (m_out.dropRules.size() < m_blocks.size())
            m_out.dropRules.resize(m_blocks.size());
        BlockDropRule& rule = m_out.dropRules[f];
        for (const auto& [k, v] : s.keys) {
            if (k == "item") {
                if (v == "none") {
                    m_out.items.setDrop(*b, {});
                } else if (auto st = stack(v, s.line)) {
                    m_out.items.setDrop(*b, *st);
                }
            } else if (k == "chance") {
                // chance = item [count or min-max] [chance%]
                LootDrop d;
                const Entry e = lootEntry(v, s.line, d);
                if (e == Entry::Bad)
                    return;
                if (e == Entry::Ok)
                    rule.chance.push_back(d);
            } else if (k == "xp") {
                auto r = parseRange(v);
                if (!r || r->second > 0xFFFF) {
                    error(s.line, "bad xp '" + v + "'");
                    return;
                }
                rule.xpMin = static_cast<u16>(r->first);
                rule.xpMax = static_cast<u16>(r->second);
            } else if (k == "keep") {
                auto t = parseTool(v);
                if (!t || *t == ToolType::None) {
                    error(s.line, "bad keep tool '" + v + "'");
                    return;
                }
                rule.keepWith = *t;
            } else {
                error(s.line, "unknown drop key '" + k + "'");
                return;
            }
        }
    }

    enum class Entry { Ok, Skip, Bad };
    // "item [count or min-max] [chance%]", shared by [loot] drops and [drop] chances.
    Entry lootEntry(const std::string& v, usize line, LootDrop& d) {
        const std::vector<std::string_view> w = words(v);
        if (w.empty() || w.size() > 3) {
            error(line, "bad drop entry '" + v + "'");
            return Entry::Bad;
        }
        auto item = m_out.items.find(w[0]);
        if (!item || *item == kNoItem) {
            warn(line, "unknown item '" + std::string(w[0]) + "'");
            return Entry::Skip;
        }
        d.item = *item;
        for (usize i = 1; i < w.size(); ++i) {
            if (w[i].back() == '%') {
                auto pct = parseFloat(w[i].substr(0, w[i].size() - 1));
                if (!pct || *pct < 0.0f || *pct > 100.0f) {
                    error(line, "bad drop chance '" + std::string(w[i]) + "'");
                    return Entry::Bad;
                }
                d.chance = *pct / 100.0f;
            } else if (auto r = parseRange(w[i]); r && r->second > 0 && r->second <= 0xFFFF) {
                d.min = static_cast<u16>(r->first);
                d.max = static_cast<u16>(r->second);
            } else {
                error(line, "bad drop count '" + std::string(w[i]) + "'");
                return Entry::Bad;
            }
        }
        return Entry::Ok;
    }

    // [profession farmer]: title, workstation blocks and offers
    // ("offer = 20 wheat -> 1 jade", "offer = 3 jade + 1 stick -> 1 iron_hoe uses 3",
    // "offer = 12 jade + 1 book -> 1 enchanted_book enchant mend 1 uses 2").
    // Offers naming unknown items are skipped with a warning.
    void profession(const Section& s) {
        for (const Profession& p : m_out.professions)
            if (p.name == s.name) {
                error(s.line, "duplicate profession '" + s.name + "'");
                return;
            }
        Profession p;
        bool namedWorkstation = false;
        p.name = s.name;
        p.title = s.name;
        if (!p.title.empty() && p.title[0] >= 'a' && p.title[0] <= 'z')
            p.title[0] = static_cast<char>(p.title[0] - 'a' + 'A');
        for (const auto& [k, v] : s.keys) {
            if (k == "title") {
                p.title = v;
            } else if (k == "workstation") {
                namedWorkstation = true;
                for (std::string_view name : words(v))
                    if (auto id = block(name, s.line))
                        p.workstations.push_back(m_out.familyOf(*id));
            } else if (k == "offer") {
                const Entry e = offer(v, s.line, p.offers);
                if (e == Entry::Bad)
                    return;
            } else {
                error(s.line, "unknown profession key '" + k + "'");
                return;
            }
        }
        // Its workstation block is not in this build: no villager can take it
        // up, and it must not become the fallback trade either.
        if (namedWorkstation && p.workstations.empty()) {
            warn(s.line, "profession '" + s.name + "' has no known workstation: skipped");
            return;
        }
        if (m_out.professions.size() >= kNoProfession) {
            error(s.line, "too many professions");
            return;
        }
        m_out.professions.push_back(std::move(p));
    }

    Entry offer(const std::string& v, usize line, std::vector<TradeOffer>& out) {
        const usize arrow = v.find("->");
        if (arrow == std::string::npos) {
            error(line, "bad offer '" + v + "' (expected 'price -> goods')");
            return Entry::Bad;
        }
        TradeOffer o;
        std::string_view right = trim(std::string_view(v).substr(arrow + 2));
        if (const usize u = right.find(" uses "); u != std::string_view::npos) {
            auto n = parseCount(trim(right.substr(u + 6)));
            if (!n || *n == 0 || *n > 255) {
                error(line, "bad offer uses in '" + v + "'");
                return Entry::Bad;
            }
            o.maxUses = static_cast<u8>(*n);
            right = trim(right.substr(0, u));
        }
        // "... -> 1 enchanted_book enchant mend 1 [sturdy 3 ...]": the goods come enchanted.
        std::vector<Enchant> enchants;
        if (const usize e = right.find(" enchant "); e != std::string_view::npos) {
            const std::vector<std::string_view> w = words(right.substr(e + 9));
            if (w.empty() || w.size() % 2 != 0 || w.size() / 2 > kMaxEnchants) {
                error(line, "bad offer enchantments in '" + v + "' (expected 'enchant <name> <level> ...')");
                return Entry::Bad;
            }
            for (usize i = 0; i < w.size(); i += 2) {
                const EnchantId id = enchantByName(w[i]);
                auto level = parseCount(w[i + 1]);
                if (id == EnchantId::None || !level || *level == 0 || *level > enchantInfo(id).maxLevel) {
                    error(line, "bad enchantment '" + std::string(w[i]) + " " + std::string(w[i + 1]) + "' in offer");
                    return Entry::Bad;
                }
                enchants.push_back({static_cast<u8>(id), static_cast<u8>(*level)});
            }
            right = trim(right.substr(0, e));
        }
        const std::vector<std::string_view> costs = split(std::string_view(v).substr(0, arrow), '+');
        if (costs.empty() || costs.size() > 2) {
            error(line, "bad offer price in '" + v + "' (one or two stacks)");
            return Entry::Bad;
        }
        bool known = true;
        const auto parse = [&](std::string_view text, ItemStack& into) {
            auto parsed = parseStackText(text);
            if (!parsed)
                return false;
            auto item = m_out.items.find(parsed->second);
            if (!item || *item == kNoItem) {
                warn(line, "unknown item '" + std::string(parsed->second) + "' in offer");
                known = false;
                return true;
            }
            into = ItemStack{*item, static_cast<u16>(parsed->first), 0};
            return true;
        };
        if (!parse(costs[0], o.cost) || (costs.size() == 2 && !parse(costs[1], o.cost2)) || !parse(right, o.result)) {
            error(line, "bad item stack in offer '" + v + "'");
            return Entry::Bad;
        }
        if (!known)
            return Entry::Skip;
        for (const Enchant& en : enchants)
            addEnchant(o.result, en);
        if (o.result.count > m_out.items.maxStack(o.result.item)) {
            error(line, "offer gives more than one stack in '" + v + "'");
            return Entry::Bad;
        }
        out.push_back(o);
        return Entry::Ok;
    }

    void loot(const Section& s) {
        LootTable t;
        t.creature = s.name;
        for (const auto& [k, v] : s.keys) {
            if (k == "xp") {
                auto r = parseRange(v);
                if (!r || r->second > 0x7FFF) {
                    error(s.line, "bad xp '" + v + "'");
                    return;
                }
                t.xpMin = static_cast<i16>(r->first);
                t.xpMax = static_cast<i16>(r->second);
                continue;
            }
            if (k != "drop") {
                error(s.line, "unknown loot key '" + k + "'");
                return;
            }
            LootDrop d;
            const Entry e = lootEntry(v, s.line, d);
            if (e == Entry::Bad)
                return;
            if (e == Entry::Ok)
                t.drops.push_back(d);
        }
        // A later section for the same creature adds to its table (food
        // items are defined after the first loot sections).
        for (LootTable& old : m_out.loot)
            if (old.creature == t.creature) {
                old.drops.insert(old.drops.end(), t.drops.begin(), t.drops.end());
                return;
            }
        m_out.loot.push_back(std::move(t));
    }

    // [fuel]  coal charcoal = 8   tag:wood = 0.5: smelts per item (or per
    // item with a tag); a later line overrides an earlier one.
    void buckets(const Section& s) {
        for (const auto& [k, v] : s.keys) {
            ItemId* slot = k == "empty" ? &m_out.emptyBucket
                           : k == "water" ? &m_out.waterBucket
                           : k == "lava"  ? &m_out.lavaBucket
                                          : nullptr;
            if (!slot) {
                error(s.line, "unknown key '" + k + "'");
                continue;
            }
            auto item = m_out.items.find(v);
            if (!item || *item == kNoItem) {
                warn(s.line, "unknown item '" + v + "'");
                continue;
            }
            *slot = *item;
        }
    }

    void fuel(const Section& s) {
        m_out.fuel.resize(m_out.items.size(), 0.0f);
        for (const auto& [k, v] : s.keys) {
            auto smelts = parseFloat(v);
            if (!smelts || !(*smelts > 0.0f)) {
                error(s.line, "bad fuel value '" + v + "'");
                continue;
            }
            for (std::string_view name : words(k)) {
                if (name.starts_with("tag:")) {
                    const std::string_view tag = name.substr(4);
                    bool any = false;
                    for (usize i = 1; i < m_out.items.size(); ++i)
                        if (m_out.items.info(static_cast<ItemId>(i)).hasTag(tag)) {
                            m_out.fuel[i] = *smelts;
                            any = true;
                        }
                    if (!any)
                        warn(s.line, "no item has tag '" + std::string(tag) + "'");
                    continue;
                }
                auto item = m_out.items.find(name);
                if (!item || *item == kNoItem) {
                    warn(s.line, "unknown item '" + std::string(name) + "'");
                    continue;
                }
                m_out.fuel[*item] = *smelts;
            }
        }
    }

    // [exploration]  map = map, compass = compass, clock = clock, spyglass = spyglass
    void exploration(const Section& s) {
        for (const auto& [k, v] : s.keys) {
            ItemId* slot = k == "map" ? &m_out.mapItem
                : k == "compass"      ? &m_out.compassItem
                : k == "clock"        ? &m_out.clockItem
                : k == "spyglass"     ? &m_out.spyglassItem
                                      : nullptr;
            if (!slot) {
                error(s.line, "unknown exploration key '" + k + "'");
                continue;
            }
            auto item = m_out.items.find(v);
            if (!item || *item == kNoItem) {
                warn(s.line, "unknown item '" + v + "'");
                continue;
            }
            *slot = *item;
        }
    }

    // [brew]  water_bottle + brimstone_dust = murky_potion
    void brew(const Section& s) {
        for (const auto& [k, v] : s.keys) {
            const std::vector<std::string_view> parts = split(k, '+');
            if (parts.size() != 2 || words(v).size() != 1) {
                error(s.line, "bad brew '" + k + " = " + v + "' (base + ingredient = result)");
                continue;
            }
            auto base = m_out.items.find(trim(parts[0]));
            auto ing = m_out.items.find(trim(parts[1]));
            auto res = m_out.items.find(v);
            if (!base || !ing || !res || *base == kNoItem || *ing == kNoItem || *res == kNoItem) {
                warn(s.line, "unknown item in brew '" + k + " = " + v + "'");
                continue;
            }
            if (m_out.brewFor(*base, *ing)) {
                error(s.line, "duplicate brew '" + k + "'");
                continue;
            }
            m_out.brewing.push_back({*base, *ing, *res});
        }
    }

    // [brewing]  stand = brewing_stand   fuel = brimstone_dust 20
    void brewing(const Section& s) {
        for (const auto& [k, v] : s.keys) {
            if (k == "stand") {
                if (auto b = block(v, s.line))
                    m_out.brewingStandBlock = m_out.familyOf(*b);
            } else if (k == "fuel") {
                const std::vector<std::string_view> w = words(v);
                auto item = w.empty() ? std::nullopt : m_out.items.find(w[0]);
                auto n = w.size() == 2 ? parseCount(w[1]) : std::optional<u32>(20u);
                if (!n || *n == 0 || *n > 0xFFFF || w.size() > 2) {
                    error(s.line, "bad brewing fuel '" + v + "' (item [brews])");
                    continue;
                }
                if (!item || *item == kNoItem) {
                    warn(s.line, "unknown item '" + v + "'");
                    continue;
                }
                m_out.brewingFuel = *item;
                m_out.brewsPerFuel = static_cast<u16>(*n);
            } else {
                error(s.line, "unknown brewing key '" + k + "'");
            }
        }
    }

    void recipe(const Section& s) {
        Recipe r;
        r.name = s.name;
        bool hasIn = false;
        for (const auto& [k, v] : s.keys) {
            if (k == "in") {
                hasIn = true;
                for (std::string_view part : split(v, ',')) {
                    auto st = stack(part, s.line);
                    if (!st)
                        return; // unknown input: skip the recipe (warned)
                    auto same = std::find_if(r.inputs.begin(), r.inputs.end(),
                                             [&](const ItemStack& x) { return x.item == st->item; });
                    if (same != r.inputs.end())
                        same->count = static_cast<u16>(std::min<u32>(0xFFFF, u32{same->count} + st->count));
                    else
                        r.inputs.push_back(*st);
                }
            } else if (k == "out") {
                auto st = stack(v, s.line);
                if (!st)
                    return;
                r.output = *st;
            } else if (k == "station") {
                auto b = block(v, s.line);
                if (!b)
                    return;
                r.station = v;
                r.stationBlock = *b;
            } else if (k == "xp") {
                auto f = parseFloat(v);
                if (!f || *f < 0.0f) {
                    error(s.line, "bad xp '" + v + "'");
                    return;
                }
                r.xp = *f;
            } else {
                error(s.line, "unknown recipe key '" + k + "'");
                return;
            }
        }
        if (!hasIn || r.inputs.empty() || r.output.empty()) {
            error(s.line, "recipe '" + s.name + "' needs 'in' and 'out'");
            return;
        }
        if (r.station == "furnace") {
            // Smelting: one input item, cooked with fuel from the furnace's fuel slot.
            if (r.inputs.size() != 1) {
                error(s.line, "smelting recipe '" + s.name + "' takes one input (fuel goes in the fuel slot)");
                return;
            }
            r.smelting = true;
            m_out.furnaceBlock = m_out.familyOf(r.stationBlock);
        }
        if (m_out.smithingBlock != world::kInvalidBlock && r.stationBlock != world::kInvalidBlock &&
            m_out.familyOf(r.stationBlock) == m_out.smithingBlock) {
            // Smithing: base gear (one) + addition, at the smithing table.
            if (r.inputs.size() != 2 || r.inputs[0].count != 1) {
                error(s.line, "smithing recipe '" + s.name + "' takes the base item (one) then the addition");
                return;
            }
            r.smithing = true;
        }
        if (m_out.recipes.add(std::move(r)) == kNoRecipe)
            error(s.line, "duplicate recipe '" + s.name + "'");
    }

    const world::BlockRegistry& m_blocks;
    Content& m_out;
    const BlockFamilyFn& m_family;
    ContentLoadResult& m_r;
    std::vector<Section> m_deferred;
    struct PendingRepair {
        ItemId item;
        std::string names;
        usize line;
    };
    std::vector<PendingRepair> m_repairs;
};

u64 fnv(u64 h, std::string_view s) {
    for (char c : s) {
        h ^= static_cast<u8>(c);
        h *= 0x100000001B3ull;
    }
    return hashCombine(h, s.size());
}

u64 contentHash(const Content& c) {
    u64 h = 0xCBF29CE484222325ull;
    for (usize i = 0; i < c.items.size(); ++i) {
        const ItemDesc& d = c.items.info(static_cast<ItemId>(i));
        h = fnv(h, d.name);
        h = hashCombine(h, (u64{d.maxStack} << 16) | static_cast<u64>(d.kind));
        if (d.isWeapon())
            h = hashCombine(h, (u64{d.weapon.damageMin} << 40) | (u64{d.weapon.damageMax} << 24) |
                                   (u64{d.weapon.ammo} << 8) | static_cast<u64>(d.weapon.type));
        h = hashCombine(h, (u64{d.durability} << 32) | (u64{d.tool.tier} << 8) | static_cast<u64>(d.tool.type));
        h = hashCombine(h, static_cast<u64>(d.tool.speed * 1000.0f));
        h = hashCombine(h, d.enchantability);
        for (ItemId r : d.repairWith)
            h = hashCombine(h, r);
        if (d.isArmor())
            h = hashCombine(h, (u64{static_cast<u8>(d.armor.slot)} << 32) | (u64{d.armor.defense} << 16) |
                                   (u64{d.armor.toughness} << 8) |
                                   static_cast<u64>(d.armor.fireProtection * 100.0f));
        for (const EffectGrant& g : d.effects)
            h = hashCombine(h, (u64{static_cast<u8>(g.type)} << 40) | (u64{g.amplifier} << 32) |
                                   (static_cast<u64>(g.seconds * 10.0f) << 8) | static_cast<u64>(g.chance * 100.0f));
        if (d.isDrinkable() || d.isSplash() || d.isShield())
            h = hashCombine(h, (u64{d.drink.leftover} << 32) | (u64{d.drink.splash} << 24) |
                                   (u64{d.drink.clearsEffects} << 16) | static_cast<u64>(d.shield.raiseSeconds * 100.0f));
        if (d.isFood())
            h = hashCombine(h, (u64{d.food.points} << 48) | (u64{d.food.leftover} << 32) |
                                   (u64{d.food.alwaysEdible} << 31) |
                                   (static_cast<u64>(d.food.saturation * 1000.0f) << 12) |
                                   static_cast<u64>(d.food.eatSeconds * 100.0f));
    }
    for (usize b = 0; b < c.mining.size(); ++b)
        if (c.mining[b].tool != ToolType::None)
            h = hashCombine(h, (u64{b} << 16) | (u64{static_cast<u8>(c.mining[b].minTier)} << 8) |
                                   static_cast<u64>(c.mining[b].tool));
    for (usize b = 0; b < c.dropRules.size(); ++b) {
        const BlockDropRule& d = c.dropRules[b];
        if (d.keepWith != ToolType::None)
            h = hashCombine(h, (u64{b} << 8) | static_cast<u64>(d.keepWith));
        for (const LootDrop& l : d.chance)
            h = hashCombine(h, (u64{b} << 48) | (u64{l.item} << 32) | (u64{l.min} << 16) | l.max);
        if (d.givesXp())
            h = hashCombine(h, (u64{b} << 32) | (u64{d.xpMin} << 16) | d.xpMax);
    }
    h = hashCombine(h, (u64{c.enchantingTableBlock} << 48) | (u64{c.anvilBlock} << 32) | (u64{c.grindstoneBlock} << 16) |
                           c.smithingBlock);
    h = hashCombine(h, (u64{c.bookshelfBlock} << 48) | (u64{c.enchantFuel} << 32) | (u64{c.book} << 16) | c.enchantedBook);
    for (const Recipe& r : c.recipes.all()) {
        h = fnv(h, r.name);
        h = fnv(h, r.station);
        for (const ItemStack& s : r.inputs)
            h = hashCombine(h, (u64{s.item} << 16) | s.count);
        h = hashCombine(h, (u64{r.output.item} << 16) | r.output.count);
        h = hashCombine(h, static_cast<u64>(r.xp * 100.0f) | (r.smithing ? 1ull << 40 : 0ull));
    }
    for (usize i = 0; i < c.fuel.size(); ++i)
        if (c.fuel[i] > 0.0f)
            h = hashCombine(h, (u64{i} << 32) | static_cast<u64>(c.fuel[i] * 1000.0f));
    for (const Profession& p : c.professions) {
        h = fnv(h, p.name);
        h = fnv(h, p.title);
        for (world::BlockId b : p.workstations)
            h = hashCombine(h, b);
        for (const TradeOffer& o : p.offers)
            for (const ItemStack& st : {o.cost, o.cost2, o.result})
            {
                h = hashCombine(h, (u64{o.maxUses} << 32) | (u64{st.item} << 16) | st.count);
                for (const Enchant& en : st.enchants)
                    h = hashCombine(h, (u64{en.id} << 8) | en.level);
            }
    }
    return h;
}

} // namespace

ContentLoadResult loadContent(std::string_view text, const world::BlockRegistry& blocks, Content& out,
                              const BlockFamilyFn& family) {
    ContentLoadResult r;
    out = Content{};
    Loader loader(blocks, out, family, r);
    loader.registerBlockItems();
    loader.run(text);
    loader.resolveDeferred();
    out.mining.resize(blocks.size());
    out.fuel.resize(out.items.size(), 0.0f);
    out.dropRules.resize(blocks.size());
    if (auto campfire = blocks.find("campfire"))
        out.campfireBlock = out.familyOf(*campfire);
    out.hash = contentHash(out);
    return r;
}

ContentLoadResult loadContentFile(const std::string& path, const world::BlockRegistry& blocks, Content& out,
                                  const BlockFamilyFn& family) {
    auto text = fs::readText(path);
    if (!text) {
        ContentLoadResult r;
        r.errors.push_back("cannot read content file '" + path + "'");
        out = Content{};
        return r;
    }
    return loadContent(*text, blocks, out, family);
}

std::vector<world::BlockId> unobtainableBlocks(const Content& content, const world::BlockRegistry& blocks,
                                               const BlockFamilyFn& family) {
    const auto fam = [&](world::BlockId b) { return family ? family(b) : b; };
    std::vector<bool> have(content.items.size(), false);
    // A block gives its drop once a tool that harvests it is obtainable.
    const auto harvestable = [&](world::BlockId b) {
        const MiningRule rule = content.miningFor(b);
        if (rule.minTier < 0)
            return true;
        for (usize i = 1; i < content.items.size(); ++i) {
            const ToolStats& t = content.items.info(static_cast<ItemId>(i)).tool;
            if (have[i] && t.type == rule.tool && static_cast<i32>(t.tier) >= rule.minTier)
                return true;
        }
        return false;
    };
    // Everything breaking `b` can give: its fixed drop and chance drops once
    // a tool harvests it, and the block itself once its keep-whole tool is had.
    const auto give = [&](world::BlockId b) {
        bool changed = false;
        const auto add = [&](ItemId it) {
            if (it != kNoItem && it < have.size() && !have[it])
                have[it] = changed = true;
        };
        if (harvestable(b)) {
            add(content.items.dropFor(b).empty() ? kNoItem : content.items.dropFor(b).item);
            if (const BlockDropRule* rule = content.dropRuleFor(b))
                for (const LootDrop& l : rule->chance)
                    if (l.chance > 0.0f && l.max > 0)
                        add(l.item);
        }
        if (const BlockDropRule* rule = content.dropRuleFor(b); rule && rule->keepWith != ToolType::None)
            for (usize i = 1; i < content.items.size(); ++i)
                if (have[i] && content.items.info(static_cast<ItemId>(i)).tool.type == rule->keepWith) {
                    add(content.items.itemForBlock(b));
                    break;
                }
        return changed;
    };
    // Fixed point: drops of natural blocks, recipes with every input
    // obtainable, and drops of blocks you can place.
    for (bool changed = true; changed;) {
        changed = false;
        for (world::BlockId b : content.natural)
            changed = give(fam(b)) || changed;
        // Creatures live in the world, so their loot counts as natural (leather for books).
        for (const LootTable& t : content.loot)
            for (const LootDrop& l : t.drops)
                if (l.item != kNoItem && l.item < have.size() && l.chance > 0.0f && l.max > 0 && !have[l.item])
                    have[l.item] = changed = true;
        bool fuel = false; // smelting also needs something to burn
        for (usize i = 1; i < content.items.size() && !fuel; ++i)
            fuel = have[i] && content.fuelSmelts(static_cast<ItemId>(i)) > 0.0f;
        for (const Recipe& r : content.recipes.all()) {
            if (have[r.output.item] || (r.smelting && !fuel))
                continue;
            const bool ok = std::all_of(r.inputs.begin(), r.inputs.end(), [&](const ItemStack& s) { return have[s.item]; })
                && (r.stationBlock == world::kInvalidBlock || have[content.items.itemForBlock(fam(r.stationBlock))]);
            if (ok)
                have[r.output.item] = changed = true;
        }
        for (usize i = 1; i < content.items.size(); ++i) {
            const ItemDesc& d = content.items.info(static_cast<ItemId>(i));
            if (have[i] && d.block != world::kInvalidBlock)
                changed = give(d.block) || changed;
        }
    }
    std::unordered_set<world::BlockId> skip(content.unobtainable.begin(), content.unobtainable.end());
    // Blocks a hoe makes in the world ([till]) are reached without an item of
    // their own: farmland is hoed from grass or dirt, and breaks back into dirt.
    bool hoe = false;
    for (usize i = 1; i < content.items.size() && !hoe; ++i)
        hoe = have[i] && content.items.info(static_cast<ItemId>(i)).tool.type == ToolType::Hoe;
    if (hoe) {
        const std::unordered_set<world::BlockId> natural(content.natural.begin(), content.natural.end());
        for (const auto& [from, to] : content.tilling) {
            const ItemId fromItem = content.items.itemForBlock(from);
            if (natural.contains(fam(from)) || (fromItem != kNoItem && have[fromItem]))
                skip.insert(to);
        }
    }
    std::vector<world::BlockId> missing;
    for (usize i = 1; i < blocks.size(); ++i) {
        const auto id = static_cast<world::BlockId>(i);
        if (fam(id) != id || skip.contains(id))
            continue;
        const ItemId item = content.items.itemForBlock(id);
        if (item == kNoItem || !have[item])
            missing.push_back(id);
    }
    return missing;
}

} // namespace dc::items
