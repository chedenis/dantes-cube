#pragma once
// Saved player state (inventory, position, hotbar slot) as text, keyed by
// player name. Items are stored by name, so a save survives content changes
// that renumber items; unknown items are dropped with a warning.
//
//     dcplayers 1
//     player Dante
//     pos 12.5 31 -4.5
//     hotbar 2
//     bed 10 30 -6
//     food 17 2.5 1.25           # food bar, saturation, exhaustion
//     effect speed 0 143.5       # status effect, amplifier, seconds left
//     slot 0 oak_planks 12
//     xp 352 91827               # experience points, enchanting seed
//     slot 3 iron_sword 1 7      # unique items keep their instance id
//     slot 4 iron_pickaxe 1 0 12 ench swift 3 sturdy 1 rc 1  # enchant.hpp extras
//     end

#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "dc/core/types.hpp"
#include "dc/items/effects.hpp"
#include "dc/items/hunger.hpp"
#include "dc/items/inventory.hpp"

namespace dc::items {

struct SavedPlayer {
    std::string name;
    bool hasPosition = false;
    vec3 position{0.0f};
    u8 selectedSlot = 0;
    bool hasBed = false;  // spawn point: the bed last slept in
    ivec3 bed{0};
    bool hasHunger = false; // false: older save, start with a full bar
    HungerState hunger;
    u32 xp = 0;          // experience points (dc/items/enchant.hpp)
    u32 enchantSeed = 0; // fixes the enchanting table's offers until the next enchant
    EffectState effects;
    Inventory inventory;
};

std::string encodeSavedPlayers(std::span<const SavedPlayer> players, const ItemRegistry& items);

// Malformed lines and unknown items are skipped and reported in `warnings`.
std::vector<SavedPlayer> decodeSavedPlayers(std::string_view text, const ItemRegistry& items,
                                            std::vector<std::string>* warnings = nullptr);

} // namespace dc::items
