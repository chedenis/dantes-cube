// Experience, enchanting, anvils, grindstones and smithing (docs/enchanting.md).

#include "dc/items/enchant.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <format>

#include "dc/core/hash.hpp"

namespace dc::items {

// ---- Experience --------------------------------------------------------------

u32 xpToNextLevel(u32 level) {
    if (level >= 31)
        return 9 * level - 158;
    if (level >= 16)
        return 5 * level - 38;
    return 2 * level + 7;
}

u32 xpForLevel(u32 level) {
    u32 total = 0;
    for (u32 l = 0; l < level; ++l)
        total += xpToNextLevel(l);
    return total;
}

XpLevel xpLevelOf(u32 totalPoints) {
    XpLevel out;
    u32 left = totalPoints;
    while (left >= xpToNextLevel(out.level)) {
        left -= xpToNextLevel(out.level);
        ++out.level;
    }
    out.points = left;
    out.progress = static_cast<f32>(left) / static_cast<f32>(xpToNextLevel(out.level));
    return out;
}

std::optional<u32> spendLevels(u32 totalPoints, u32 levels) {
    const XpLevel lv = xpLevelOf(totalPoints);
    if (lv.level < levels)
        return std::nullopt;
    const u32 newLevel = lv.level - levels;
    const u32 next = xpToNextLevel(newLevel);
    const u32 into = std::min(next - 1, static_cast<u32>(lv.progress * static_cast<f32>(next)));
    return xpForLevel(newLevel) + into;
}

u32 xpDroppedOnDeath(u32 totalPoints) { return std::min<u32>(7 * xpLevelOf(totalPoints).level, 100); }

std::vector<u16> splitXpOrbs(u32 points) {
    static constexpr u16 kSizes[] = {2477, 1237, 617, 307, 149, 73, 37, 17, 7, 3, 1};
    std::vector<u16> out;
    while (points > 0)
        for (u16 s : kSizes)
            if (points >= s) {
                out.push_back(s);
                points -= s;
                break;
            }
    return out;
}

// ---- Enchantments ------------------------------------------------------------

namespace {

using E = EnchantId;
using T = EnchantTarget;

// id, name, display, max, target, weight, minPower, perLevel, span, treasure, conflict
constexpr EnchantInfo kCatalog[] = {
    {E::None, "none", "None", 0, T::Wearable, 0, 0, 0, 0, true, E::None},
    {E::Keen, "keen", "Keen", 5, T::Melee, 10, 1, 11, 20, false, E::Slayer},
    {E::Slayer, "slayer", "Slayer", 5, T::Melee, 5, 5, 8, 20, false, E::Keen},
    {E::Gust, "gust", "Gust", 2, T::Melee, 5, 5, 20, 50, false, E::None},
    {E::Plunder, "plunder", "Plunder", 3, T::Melee, 2, 15, 9, 50, false, E::None},
    {E::Draw, "draw", "Draw", 5, T::Bow, 10, 1, 10, 15, false, E::None},
    {E::Recoil, "recoil", "Recoil", 2, T::Bow, 2, 12, 20, 25, false, E::None},
    {E::Endless, "endless", "Endless", 1, T::Bow, 1, 20, 0, 30, false, E::Mend},
    {E::Swift, "swift", "Swift", 5, T::Tool, 10, 1, 10, 50, false, E::None},
    {E::Gentle, "gentle", "Gentle", 1, T::Tool, 1, 15, 0, 50, false, E::Bounty},
    {E::Bounty, "bounty", "Bounty", 3, T::Tool, 2, 15, 9, 50, false, E::Gentle},
    {E::Guard, "guard", "Guard", 4, T::Armor, 10, 1, 11, 11, false, E::None},
    {E::Emberward, "emberward", "Emberward", 4, T::Armor, 5, 10, 8, 8, false, E::None},
    {E::Arrowward, "arrowward", "Arrowward", 4, T::Armor, 5, 3, 6, 6, false, E::None},
    {E::Featherfall, "featherfall", "Featherfall", 4, T::Feet, 5, 5, 6, 6, false, E::None},
    {E::Gills, "gills", "Gills", 3, T::Head, 2, 10, 10, 30, false, E::None},
    {E::Bramble, "bramble", "Bramble", 3, T::Armor, 1, 10, 20, 50, false, E::None},
    {E::Sturdy, "sturdy", "Sturdy", 3, T::Wearable, 5, 5, 8, 50, false, E::None},
    {E::Mend, "mend", "Mend", 1, T::Wearable, 2, 25, 0, 50, true, E::Endless},
};
static_assert(std::size(kCatalog) == kEnchantCount);

// Deterministic random numbers from a seed.
struct Rng {
    u64 state;
    u64 next() { return state = mix64(state); }
    u32 below(u32 n) { return n == 0 ? 0u : static_cast<u32>(next() % n); }
    f32 unit() { return static_cast<f32>(next() >> 40) / static_cast<f32>(1ull << 24); }
};

u32 minPowerOf(const EnchantInfo& e, u32 level) { return e.minPower + (level - 1) * e.perLevel; }

const ItemDesc* descOf(const Content& content, ItemId item) {
    return content.items.valid(item) ? &content.items.info(item) : nullptr;
}

bool isBook(const Content& content, ItemId item) {
    return item != kNoItem && (item == content.book || item == content.enchantedBook);
}

// Anvil cost per level, from how rare the enchantment is.
u32 anvilMultiplier(const EnchantInfo& e, bool fromBook) {
    const u32 m = e.weight >= 10 ? 1u : e.weight >= 5 ? 2u : e.weight >= 2 ? 4u : 8u;
    return fromBook ? std::max(1u, m / 2) : m;
}

void clearEnchants(ItemStack& s) { s.enchants = {}; }

} // namespace

std::span<const EnchantInfo> enchantCatalog() { return kCatalog; }

const EnchantInfo& enchantInfo(EnchantId id) {
    const usize i = static_cast<usize>(id);
    return i < kEnchantCount ? kCatalog[i] : kCatalog[0];
}

EnchantId enchantByName(std::string_view name) {
    for (const EnchantInfo& e : kCatalog)
        if (e.id != E::None && e.name == name)
            return e.id;
    return E::None;
}

std::string enchantLabel(Enchant e) {
    static constexpr std::string_view kRoman[] = {"", "I", "II", "III", "IV", "V", "VI", "VII", "VIII", "IX", "X"};
    const EnchantInfo& info = enchantInfo(static_cast<EnchantId>(e.id));
    std::string out(info.displayName);
    if (info.maxLevel > 1 || e.level > 1)
        out += " " + std::string(e.level < std::size(kRoman) ? kRoman[e.level] : std::string_view("X+"));
    return out;
}

u8 enchantLevel(const ItemStack& stack, EnchantId id) {
    for (const Enchant& e : stack.enchants)
        if (e.level != 0 && e.id == static_cast<u8>(id))
            return e.level;
    return 0;
}

bool isEnchanted(const ItemStack& stack) {
    for (const Enchant& e : stack.enchants)
        if (e.level != 0)
            return true;
    return false;
}

bool addEnchant(ItemStack& stack, Enchant e) {
    if (e.level == 0 || e.id == 0)
        return false;
    for (Enchant& have : stack.enchants)
        if (have.level != 0 && have.id == e.id) {
            have.level = e.level;
            return true;
        }
    for (Enchant& slot : stack.enchants)
        if (slot.level == 0) {
            slot = e;
            return true;
        }
    return false;
}

bool enchantFits(const Content& content, ItemId item, EnchantId id) {
    if (id == E::None || static_cast<usize>(id) >= kEnchantCount)
        return false;
    if (isBook(content, item))
        return true;
    const ItemDesc* d = descOf(content, item);
    if (!d)
        return false;
    switch (enchantInfo(id).target) {
    case T::Melee:
        return d->isWeapon() && d->weapon.type != WeaponClass::Bow;
    case T::Bow:
        return d->weapon.type == WeaponClass::Bow;
    case T::Tool:
        return d->tool.type != ToolType::None;
    case T::Armor:
        return d->isArmor();
    case T::Head:
        return d->armor.slot == ArmorSlot::Head;
    case T::Feet:
        return d->armor.slot == ArmorSlot::Feet;
    case T::Wearable:
        return d->durability > 0;
    }
    return false;
}

bool enchantConflicts(const ItemStack& stack, EnchantId id) {
    const EnchantId other = enchantInfo(id).conflictsWith;
    return other != E::None && enchantLevel(stack, other) > 0;
}

// ---- Effects -----------------------------------------------------------------

f32 enchantDamageBonus(const ItemStack& weapon, bool targetIsMonster) {
    f32 bonus = 0.0f;
    if (const u8 k = enchantLevel(weapon, E::Keen))
        bonus += 0.5f * static_cast<f32>(k) + 0.5f;
    if (const u8 s = enchantLevel(weapon, E::Slayer); s && targetIsMonster)
        bonus += 2.5f * static_cast<f32>(s);
    return bonus;
}

f32 bowDamageMultiplier(const ItemStack& bow) {
    const u8 d = enchantLevel(bow, E::Draw);
    return d ? 1.0f + 0.25f * static_cast<f32>(d + 1) : 1.0f;
}

f32 enchantKnockbackBonus(const ItemStack& held) {
    return 3.0f * static_cast<f32>(enchantLevel(held, E::Gust) + enchantLevel(held, E::Recoil));
}

f32 swiftSpeedFactor(const ItemStack& tool, f32 toolSpeed) {
    const u8 l = enchantLevel(tool, E::Swift);
    if (!l || toolSpeed <= 0.0f)
        return 1.0f;
    return (toolSpeed + static_cast<f32>(l * l) + 1.0f) / toolSpeed;
}

u32 plunderExtra(const ItemStack& weapon, u64 seed) {
    const u8 l = enchantLevel(weapon, E::Plunder);
    return l ? Rng{seed}.below(l + 1u) : 0u;
}

u32 bountyCount(const ItemStack& tool, u32 count, u64 seed) {
    const u8 l = enchantLevel(tool, E::Bounty);
    if (!l)
        return count;
    const i32 bonus = static_cast<i32>(Rng{seed}.below(l + 2u)) - 1;
    return count * static_cast<u32>(std::max(0, bonus) + 1);
}

bool sturdyWears(const ItemStack& stack, bool isArmor, u64 seed) {
    const u8 l = enchantLevel(stack, E::Sturdy);
    if (!l)
        return true;
    const f32 r = Rng{seed}.unit();
    const f32 keep = 1.0f / static_cast<f32>(l + 1);
    return isArmor ? r < 0.6f + 0.4f * keep : r < keep;
}

u32 protectionFactor(std::span<const ItemStack> worn, HitKind kind) {
    if (kind == HitKind::Other)
        return 0;
    u32 f = 0;
    for (const ItemStack& s : worn) {
        if (s.empty())
            continue;
        f += enchantLevel(s, E::Guard);
        if (kind == HitKind::Fire)
            f += 2u * enchantLevel(s, E::Emberward);
        if (kind == HitKind::Projectile)
            f += 2u * enchantLevel(s, E::Arrowward);
        if (kind == HitKind::Fall)
            f += 3u * enchantLevel(s, E::Featherfall);
    }
    return std::min(f, 20u);
}

f32 protectionReducedDamage(f32 damage, u32 factor) {
    return damage * (1.0f - 0.04f * static_cast<f32>(std::min(factor, 20u)));
}

f32 gillsBreathBonus(std::span<const ItemStack> worn) {
    u8 l = 0;
    for (const ItemStack& s : worn)
        l = std::max(l, enchantLevel(s, E::Gills));
    return 15.0f * static_cast<f32>(l);
}

u16 brambleDamage(std::span<const ItemStack> worn, u64 seed) {
    Rng rng{seed};
    u16 dmg = 0;
    for (const ItemStack& s : worn) {
        const u8 l = enchantLevel(s, E::Bramble);
        if (l && rng.unit() < 0.15f * static_cast<f32>(l))
            dmg = static_cast<u16>(dmg + 1 + rng.below(4));
    }
    return dmg;
}

// ---- Enchanting table ----------------------------------------------------------

namespace {

std::vector<Enchant> rollEnchants(const Content& content, const ItemStack& item, u32 cost, u64 seed) {
    std::vector<Enchant> out;
    const ItemDesc* d = descOf(content, item.item);
    if (!d || d->enchantability == 0 || cost == 0)
        return out;
    Rng rng{seed};
    const u32 q = d->enchantability / 4u + 1u;
    f32 level = static_cast<f32>(cost + 1 + rng.below(q) + rng.below(q));
    level *= 1.0f + (rng.unit() + rng.unit() - 1.0f) * 0.15f;
    u32 power = std::max<u32>(1, static_cast<u32>(std::lround(level)));

    // Candidates: the highest level of each enchantment whose window holds power.
    struct Cand {
        Enchant e;
        u32 weight;
    };
    std::vector<Cand> cands;
    for (const EnchantInfo& info : kCatalog) {
        if (info.id == E::None || info.treasure || !enchantFits(content, item.item, info.id))
            continue;
        for (u32 l = info.maxLevel; l >= 1; --l) {
            const u32 lo = minPowerOf(info, l);
            if (power >= lo && power <= lo + info.span) {
                cands.push_back({Enchant{static_cast<u8>(info.id), static_cast<u8>(l)}, info.weight});
                break;
            }
        }
    }
    auto pick = [&]() -> bool {
        u32 total = 0;
        for (const Cand& c : cands)
            total += c.weight;
        if (total == 0)
            return false;
        u32 r = rng.below(total);
        for (usize i = 0; i < cands.size(); ++i) {
            if (r < cands[i].weight) {
                const Enchant e = cands[i].e;
                out.push_back(e);
                const EnchantId other = enchantInfo(static_cast<EnchantId>(e.id)).conflictsWith;
                std::erase_if(cands, [&](const Cand& c) {
                    return c.e.id == e.id || static_cast<EnchantId>(c.e.id) == other;
                });
                return true;
            }
            r -= cands[i].weight;
        }
        return false;
    };
    if (!pick())
        return out;
    while (out.size() < kMaxEnchants && rng.below(50) <= power) {
        if (!pick())
            break;
        power /= 2;
    }
    return out;
}

u64 offerSeed(u32 enchantSeed, ItemId item, u32 index) {
    return hashCombine(hashCombine(mix64(enchantSeed), item), index);
}

std::array<u32, kEnchantOffers> offerCosts(u32 bookshelves, u32 enchantSeed, ItemId item) {
    const u32 b = std::min(bookshelves, kMaxBookshelves);
    std::array<u32, kEnchantOffers> costs{};
    for (u32 i = 0; i < kEnchantOffers; ++i) {
        Rng rng{offerSeed(enchantSeed, item, 100 + i)};
        const u32 base = 1 + rng.below(8) + b / 2 + rng.below(b + 1);
        u32 c = i == 0 ? std::max(base / 3, 1u) : i == 1 ? base * 2 / 3 + 1 : std::max(base, b * 2);
        costs[i] = c < i + 1 ? 0 : c;
    }
    return costs;
}

bool tableAccepts(const Content& content, const ItemStack& item) {
    const ItemDesc* d = descOf(content, item.item);
    return d && d->enchantability > 0 && !isEnchanted(item) && item.count == 1 && item.item != content.enchantedBook;
}

} // namespace

std::array<EnchantOffer, kEnchantOffers> enchantOffers(const Content& content, const ItemStack& item,
                                                       u32 bookshelves, u32 enchantSeed) {
    std::array<EnchantOffer, kEnchantOffers> out{};
    if (!tableAccepts(content, item))
        return out;
    const auto costs = offerCosts(bookshelves, enchantSeed, item.item);
    for (u32 i = 0; i < kEnchantOffers; ++i) {
        const std::vector<Enchant> list = rollEnchants(content, item, costs[i], offerSeed(enchantSeed, item.item, i));
        if (list.empty())
            continue;
        out[i].cost = static_cast<u8>(std::min<u32>(costs[i], 255));
        out[i].hint = list[Rng{offerSeed(enchantSeed, item.item, 200 + i)}.below(static_cast<u32>(list.size()))];
    }
    return out;
}

ItemStack applyEnchantOffer(const Content& content, const ItemStack& item, u32 bookshelves, u32 enchantSeed,
                            u32 index) {
    if (index >= kEnchantOffers || !tableAccepts(content, item))
        return item;
    const auto costs = offerCosts(bookshelves, enchantSeed, item.item);
    const std::vector<Enchant> list = rollEnchants(content, item, costs[index], offerSeed(enchantSeed, item.item, index));
    if (list.empty())
        return item;
    ItemStack out = item;
    if (item.item == content.book && content.enchantedBook != kNoItem)
        out.item = content.enchantedBook;
    for (const Enchant& e : list)
        addEnchant(out, e);
    return out;
}

// ---- Anvil, grindstone, smithing --------------------------------------------

StationResult anvilResult(const Content& content, const ItemStack& left, const ItemStack& right) {
    StationResult r;
    const ItemDesc* ld = descOf(content, left.item);
    if (!ld || left.empty() || right.empty() || left.count != 1)
        return r;
    ItemStack out = left;
    u32 cost = 0;
    const u16 dur = ld->durability;
    const bool material = std::find(ld->repairWith.begin(), ld->repairWith.end(), right.item) != ld->repairWith.end();
    const bool rightIsBook = right.item == content.enchantedBook && content.enchantedBook != kNoItem;
    const bool leftIsBook = left.item == content.enchantedBook && content.enchantedBook != kNoItem;
    if (material && dur > 0) {
        if (left.wear == 0)
            return r;
        const u16 per = static_cast<u16>(std::max(1, dur / 4));
        u16 used = 0;
        while (out.wear > 0 && used < right.count) {
            out.wear = static_cast<u16>(out.wear - std::min(out.wear, per));
            ++used;
        }
        cost += used;
        r.rightUsed = used;
    } else if (right.item == left.item || rightIsBook) {
        if (right.count != 1)
            return r;
        if (right.item == left.item && dur > 0) {
            const i32 remaining = (dur - left.wear) + (dur - right.wear) + dur * 12 / 100;
            const i32 wear = std::max(0, static_cast<i32>(dur) - remaining);
            if (wear < left.wear) {
                out.wear = static_cast<u16>(wear);
                cost += 2;
            }
        }
        bool any = false;
        for (const Enchant& e : right.enchants) {
            if (e.level == 0)
                continue;
            const EnchantId id = static_cast<EnchantId>(e.id);
            const EnchantInfo& info = enchantInfo(id);
            if (!leftIsBook && !enchantFits(content, left.item, id))
                continue;
            if (enchantConflicts(out, id)) {
                cost += 1;
                continue;
            }
            const u8 cur = enchantLevel(out, id);
            const u8 lvl = cur == e.level ? static_cast<u8>(std::min<u32>(cur + 1u, info.maxLevel))
                                          : std::max(cur, e.level);
            if (addEnchant(out, Enchant{e.id, lvl})) {
                any = true;
                cost += lvl * anvilMultiplier(info, rightIsBook);
            }
        }
        (void)any;
        r.rightUsed = 1;
    } else {
        return r;
    }
    ItemStack sameButCost = out;
    sameButCost.repairCost = left.repairCost;
    if (sameButCost == left)
        return StationResult{};
    cost += (1u << std::min<u32>(left.repairCost, 30)) - 1u;
    cost += (1u << std::min<u32>(right.repairCost, 30)) - 1u;
    out.repairCost = static_cast<u8>(std::min<u32>(std::max(left.repairCost, right.repairCost) + 1u, 30));
    r.output = out;
    r.levelCost = std::max(cost, 1u);
    r.tooExpensive = r.levelCost >= kAnvilMaxCost;
    return r;
}

namespace {
u32 grindXpPool(const ItemStack& s) {
    u32 pool = 0;
    for (const Enchant& e : s.enchants)
        if (e.level != 0)
            pool += minPowerOf(enchantInfo(static_cast<EnchantId>(e.id)), e.level);
    return pool;
}
} // namespace

StationResult grindstoneResult(const Content& content, const ItemStack& top, const ItemStack& bottom, u64 seed) {
    StationResult r;
    const bool a = !top.empty();
    const bool b = !bottom.empty();
    if (!a && !b)
        return r;
    u32 pool = 0;
    ItemStack out;
    if (a && b) {
        const ItemDesc* d = descOf(content, top.item);
        if (top.item != bottom.item || !d || d->durability == 0 || top.count != 1 || bottom.count != 1)
            return r;
        const u16 dur = d->durability;
        const i32 remaining = (dur - top.wear) + (dur - bottom.wear) + dur * 5 / 100;
        out = top;
        out.wear = static_cast<u16>(std::max(0, static_cast<i32>(dur) - remaining));
        pool = grindXpPool(top) + grindXpPool(bottom);
    } else {
        const ItemStack& in = a ? top : bottom;
        if (!isEnchanted(in) || in.count != 1)
            return r;
        out = in;
        pool = grindXpPool(in);
        if (in.item == content.enchantedBook && content.book != kNoItem)
            out.item = content.book;
    }
    clearEnchants(out);
    out.repairCost = 0;
    r.output = out;
    r.rightUsed = b ? 1 : 0;
    const u32 half = (pool + 1) / 2;
    r.xpReturned = half + Rng{seed}.below(half + 1);
    return r;
}

RecipeId smithingRecipeFor(const Content& content, const ItemStack& base, const ItemStack& addition) {
    if (base.empty() || addition.empty() || base.count != 1)
        return kNoRecipe;
    const auto& all = content.recipes.all();
    for (usize i = 0; i < all.size(); ++i) {
        const Recipe& rec = all[i];
        if (!rec.smithing || rec.inputs.size() != 2)
            continue;
        if (rec.inputs[0].item == base.item && rec.inputs[1].item == addition.item &&
            addition.count >= rec.inputs[1].count)
            return static_cast<RecipeId>(i);
    }
    return kNoRecipe;
}

StationResult smithingResult(const Content& content, const ItemStack& base, const ItemStack& addition) {
    StationResult r;
    const RecipeId id = smithingRecipeFor(content, base, addition);
    if (id == kNoRecipe)
        return r;
    const Recipe& rec = content.recipes.get(id);
    ItemStack out = base;
    out.item = rec.output.item;
    out.count = 1;
    // Keep the share of durability used, not the raw count (the new item may last longer).
    const ItemDesc* from = descOf(content, base.item);
    const ItemDesc* to = descOf(content, out.item);
    if (from && to && from->durability > 0 && to->durability > 0)
        out.wear = static_cast<u16>(static_cast<u32>(base.wear) * to->durability / from->durability);
    r.output = out;
    r.rightUsed = rec.inputs[1].count;
    return r;
}

// ---- Saving --------------------------------------------------------------------

std::string encodeStackExtras(const ItemStack& stack) {
    std::string out;
    if (isEnchanted(stack)) {
        out += " ench";
        for (const Enchant& e : stack.enchants)
            if (e.level != 0)
                out += std::format(" {} {}", enchantInfo(static_cast<EnchantId>(e.id)).name, e.level);
    }
    if (stack.repairCost != 0)
        out += std::format(" rc {}", stack.repairCost);
    return out;
}

bool decodeStackExtras(std::string_view rest, ItemStack& stack) {
    auto word = [&]() {
        while (!rest.empty() && (rest.front() == ' ' || rest.front() == '\t'))
            rest.remove_prefix(1);
        usize n = 0;
        while (n < rest.size() && rest[n] != ' ' && rest[n] != '\t')
            ++n;
        const std::string_view w = rest.substr(0, n);
        rest.remove_prefix(n);
        return w;
    };
    auto number = [](std::string_view s, u32& v) {
        auto [p, ec] = std::from_chars(s.data(), s.data() + s.size(), v);
        return !s.empty() && ec == std::errc{} && p == s.data() + s.size();
    };
    bool inEnch = false;
    for (std::string_view w = word(); !w.empty(); w = word()) {
        if (w == "ench") {
            inEnch = true;
        } else if (w == "rc") {
            u32 v = 0;
            if (!number(word(), v))
                return false;
            stack.repairCost = static_cast<u8>(std::min<u32>(v, 255));
            inEnch = false;
        } else if (inEnch) {
            u32 level = 0;
            if (!number(word(), level) || level == 0 || level > 255)
                return false;
            const EnchantId id = enchantByName(w);
            if (id != E::None)
                addEnchant(stack, Enchant{static_cast<u8>(id), static_cast<u8>(level)});
        } else {
            return false;
        }
    }
    return true;
}

} // namespace dc::items
