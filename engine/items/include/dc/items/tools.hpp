#pragma once
// Mining with tools: how long a block takes to break with what the player
// holds, whether it drops anything, and tool wear. Pure functions of the
// shared content, so the server (authoritative) and the client (hold-to-break
// prediction, crack stages) compute the same numbers.
//
//   seconds = hardness / speed           right tool (speed from ToolStats)
//   seconds = hardness                   by hand or another tool
//   x kUnharvestablePenalty              when the block needs a better tool
//
// A block that needs a tier (MiningRule::minTier >= 0) breaks without one
// but drops nothing.

#include <vector>

#include "dc/core/types.hpp"
#include "dc/items/content.hpp"
#include "dc/items/item.hpp"
#include "dc/world/block.hpp"

namespace dc::items {

inline constexpr f32 kUnharvestablePenalty = 3.0f;

// The held item's tool stats, or nullptr when it is not a tool (or empty).
const ToolStats* toolOf(const Content& content, const ItemStack& held);

// Whether `held` is the right tool for `block` (faster).
bool isRightTool(const Content& content, world::BlockId block, const ItemStack& held);

// Whether breaking `block` with `held` gives its drop.
bool canHarvest(const Content& content, world::BlockId block, const ItemStack& held);

// Everything breaking `block` with `held` gives, in order: nothing when
// canHarvest() fails; the block itself when `held` is its BlockDropRule's
// keepWith tool; otherwise the fixed drop (if any) and then each chance drop
// that rolls. The rolls are a pure function of `seed` (the server hashes the
// voxel and tick), so tests and replays get the same items.
std::vector<ItemStack> harvestDrops(const Content& content, world::BlockId block, const ItemStack& held, u64 seed);

// Seconds to break `block` holding `held`. 0 = instant; < 0 = unbreakable.
f32 breakSeconds(const Content& content, const world::BlockRegistry& blocks, world::BlockId block,
                 const ItemStack& held);

// Adds one use of wear to `held` if it has durability. Returns true when the
// item is used up; the caller empties the slot.
bool addWear(const Content& content, ItemStack& held, u16 uses = 1);

// 0..1 of durability left (1 for items that never wear out), for the hotbar bar.
f32 durabilityLeft(const Content& content, const ItemStack& held);

} // namespace dc::items
