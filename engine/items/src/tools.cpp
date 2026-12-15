// Mining rules shared by the server and client prediction (dc/items/tools.hpp).

#include "dc/items/tools.hpp"

#include <algorithm>
#include <atomic>

#include "dc/core/hash.hpp"
#include "dc/items/enchant.hpp"

namespace dc::items {

const ToolStats* toolOf(const Content& content, const ItemStack& held) {
    if (held.empty() || !content.items.valid(held.item))
        return nullptr;
    const ToolStats& t = content.items.info(held.item).tool;
    return t.type == ToolType::None ? nullptr : &t;
}

bool isRightTool(const Content& content, world::BlockId block, const ItemStack& held) {
    const ToolStats* t = toolOf(content, held);
    const MiningRule rule = content.miningFor(block);
    return t && rule.tool != ToolType::None && t->type == rule.tool;
}

bool canHarvest(const Content& content, world::BlockId block, const ItemStack& held) {
    const MiningRule rule = content.miningFor(block);
    if (rule.minTier < 0)
        return true;
    const ToolStats* t = toolOf(content, held);
    return t && t->type == rule.tool && static_cast<i32>(t->tier) >= rule.minTier;
}

std::vector<ItemStack> harvestDrops(const Content& content, world::BlockId block, const ItemStack& held, u64 seed) {
    std::vector<ItemStack> out;
    const BlockDropRule* rule = content.dropRuleFor(block);
    if (rule && rule->keepWith != ToolType::None) {
        const ToolStats* t = toolOf(content, held);
        if (t && t->type == rule->keepWith) {
            if (const ItemId self = content.items.itemForBlock(content.familyOf(block)); self != kNoItem)
                out.push_back({self, 1});
            return out;
        }
    }
    if (!canHarvest(content, block, held))
        return out;
    // Gentle: the block itself, like shears on leaves (when it has an item).
    if (enchantLevel(held, EnchantId::Gentle) > 0) {
        if (const ItemId self = content.items.itemForBlock(content.familyOf(block)); self != kNoItem) {
            out.push_back({self, 1});
            return out;
        }
    }
    if (ItemStack d = content.dropFor(block); !d.empty()) {
        // Bounty multiplies what ores (blocks whose drop gives XP) give.
        if (rule && rule->givesXp())
            d.count = static_cast<u16>(std::min<u32>(0xFFFF, bountyCount(held, d.count, mix64(seed ^ 0xB0))));
        out.push_back(d);
    }
    if (!rule)
        return out;
    u64 h = seed;
    const auto next = [&h] {
        h += 0x9E3779B97F4A7C15ull; // splitmix64
        u64 z = h;
        z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
        z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
        return z ^ (z >> 31);
    };
    for (const LootDrop& l : rule->chance) {
        const f32 r = static_cast<f32>(next() >> 40) * (1.0f / 16777216.0f);
        if (r >= l.chance)
            continue;
        const u16 lo = std::min(l.min, l.max), hi = std::max(l.min, l.max);
        const u16 n = static_cast<u16>(lo + next() % (u64{hi} - lo + 1));
        if (n == 0 || !content.items.valid(l.item))
            continue;
        out.push_back({l.item, n});
    }
    return out;
}

f32 breakSeconds(const Content& content, const world::BlockRegistry& blocks, world::BlockId block,
                 const ItemStack& held) {
    if (block >= blocks.size())
        return -1.0f;
    const f32 hardness = blocks.info(block).hardness;
    if (hardness <= 0.0f)
        return hardness;
    f32 seconds = hardness;
    if (isRightTool(content, block, held)) {
        const f32 speed = std::max(0.01f, toolOf(content, held)->speed);
        seconds /= speed * swiftSpeedFactor(held, speed);
    }
    if (!canHarvest(content, block, held))
        seconds *= kUnharvestablePenalty;
    return seconds;
}

bool addWear(const Content& content, ItemStack& held, u16 uses) {
    if (held.empty() || !content.items.valid(held.item))
        return false;
    const u16 durability = content.items.info(held.item).durability;
    if (durability == 0)
        return false;
    // Sturdy skips some uses. Only the server wears items, so a process-wide
    // roll counter keeps the rolls varied and repeatable for a given run.
    static std::atomic<u64> rolls{0x57D1};
    const bool armor = content.items.info(held.item).isArmor();
    const bool sturdy = enchantLevel(held, EnchantId::Sturdy) > 0;
    for (u16 i = 0; i < uses && held.wear < durability; ++i)
        if (!sturdy || sturdyWears(held, armor, mix64(rolls.fetch_add(1, std::memory_order_relaxed))))
            ++held.wear;
    return held.wear >= durability;
}

f32 durabilityLeft(const Content& content, const ItemStack& held) {
    if (held.empty() || !content.items.valid(held.item))
        return 1.0f;
    const u16 durability = content.items.info(held.item).durability;
    if (durability == 0)
        return 1.0f;
    return 1.0f - std::min(1.0f, static_cast<f32>(held.wear) / static_cast<f32>(durability));
}

} // namespace dc::items
