// Mining rules shared by the server and client prediction (dc/items/tools.hpp).

#include "dc/items/tools.hpp"

#include <algorithm>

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
    // TODO(F): keepWith tools and chance drops (tree and leaf drops workstream).
    (void)seed;
    std::vector<ItemStack> out;
    if (!canHarvest(content, block, held))
        return out;
    if (const ItemStack d = content.dropFor(block); !d.empty())
        out.push_back(d);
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
    if (isRightTool(content, block, held))
        seconds /= std::max(0.01f, toolOf(content, held)->speed);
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
    held.wear = static_cast<u16>(std::min<u32>(durability, u32{held.wear} + uses));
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
