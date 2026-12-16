#pragma once
// Plain storage (chests and barrels, workstream E): 27 slots per block, kept
// by voxel in the sim and saved to <world>/chests.dcc as text, items by name
// (like players.dcp and furnaces.dcf):
//
//     dcchests 1
//     chest 12 31 -4
//     slot 0 oak_planks 12
//     slot 5 iron_sword 1 0 7      # instance and wear when not 0
//     end
//
// Two chests side by side open as one double chest (net::ContainerKind::Chest
// with 54 slots): chestPartner() pairs them.

#include <array>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "dc/core/types.hpp"
#include "dc/items/item.hpp"

namespace dc::sim {

inline constexpr u32 kChestSlots = 27;

using ChestSlots = std::array<items::ItemStack, kChestSlots>;

struct SavedChest {
    ivec3 voxel{0};
    ChestSlots slots{};
};

inline bool chestEmpty(const ChestSlots& slots) {
    for (const items::ItemStack& s : slots)
        if (!s.empty())
            return false;
    return true;
}

std::string encodeChests(std::span<const SavedChest> chests, const items::ItemRegistry& items);

// Malformed lines and unknown items are skipped and reported in `warnings`.
std::vector<SavedChest> decodeChests(std::string_view text, const items::ItemRegistry& items,
                                     std::vector<std::string>* warnings = nullptr);

// The chest that `voxel` (a chest) pairs with into a double chest, if any:
// its first horizontal neighbour that is a chest (order -X, +X, -Z, +Z),
// provided that neighbour's own first chest neighbour is `voxel`. So pairs are
// mutual and a third chest in a row stays single.
std::optional<ivec3> chestPartner(ivec3 voxel, const std::function<bool(ivec3)>& isChest);

// Items lying on the ground, saved to <world>/dropped.dci so a save and
// reload (or a crash after an autosave) doesn't lose a death pile:
//
//     dcdropped 1
//     item 12.5 31.2 -4.5 4800 iron_sword 1 0 7 ench keen 3
//
// position, ticks left before it despawns, then the stack as a chest slot
// (name count [instance wear [extras]]).
struct SavedDropped {
    vec3 position{0.0f};
    u32 ticksLeft = 0;
    items::ItemStack stack;
};

std::string encodeDropped(std::span<const SavedDropped> items, const items::ItemRegistry& registry);
std::vector<SavedDropped> decodeDropped(std::string_view text, const items::ItemRegistry& registry,
                                        std::vector<std::string>* warnings = nullptr);

} // namespace dc::sim
