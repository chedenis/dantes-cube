#pragma once
// Brewing stands: a block with three bottle slots, an ingredient slot and a
// fuel slot that the server ticks, like a furnace. Brimstone dust is the
// fuel (Content::brewingFuel; one dust powers Content::brewsPerFuel brews).
// When the ingredient brews at least one of the bottles (Content::brewFor),
// a brew runs for SimConfig::brewSeconds; at the end every bottle that has a
// recipe with that ingredient turns into its result and one ingredient is
// used up. Taking the ingredient out or swapping it, or taking every brewable
// bottle out, stops the brew (progress resets). A charge of fuel is taken
// when a brew starts.
//
// The usual chain: a glass bottle filled at water -> water_bottle; + brimstone
// dust -> murky_potion (the base); + an ingredient -> a potion; + copper
// ingot -> stronger; + azurite -> longer; + coal -> the opposite (corrupted);
// + ash -> splash. The content file's [brew] section holds the whole table.
//
// Pure data plus rules: the sim owns the stands by voxel, replicates the one
// a player has open as net::ContainerKind::BrewingStand (slots in the order
// below; burn = fuel charges left of brewsPerFuel, cook = brew progress) and
// saves them with the world (brewing.dcb, text, items by name):
//
//     dcbrewing 1
//     stand 12 31 -4
//     fuel 17
//     brew 6.5
//     slot 0 water_bottle 1
//     slot 3 glowberry 2
//     end

#include <array>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "dc/core/types.hpp"
#include "dc/items/content.hpp"
#include "dc/items/item.hpp"

namespace dc::items {

inline constexpr u32 kBrewBottles = 3;       // slots 0, 1, 2
inline constexpr u32 kBrewIngredient = 3;
inline constexpr u32 kBrewFuel = 4;
inline constexpr u32 kBrewSlots = 5;

struct BrewingState {
    std::array<ItemStack, kBrewSlots> slots{};
    u16 fuel = 0;               // brews left on the fuel already used
    f32 brewSeconds = 0.0f;     // progress of the running brew (0 = idle)
    ItemId brewing = kNoItem;   // the ingredient the running brew started with

    bool active() const { return brewing != kNoItem; }
    bool empty() const {
        for (const ItemStack& s : slots)
            if (!s.empty())
                return false;
        return true;
    }
    bool operator==(const BrewingState&) const = default;
};

// Whether `stack` may be put into stand slot `slot`: bottles (anything that
// is a brew base or result, one per slot) into 0..2, a brewing ingredient
// into the ingredient slot, only the fuel item into the fuel slot.
bool brewingAccepts(const Content& content, u32 slot, const ItemStack& stack);

// Whether the ingredient in the stand turns at least one of its bottles into something.
bool canBrew(const Content& content, const BrewingState& stand);

// Advances a stand by `dt` seconds; one brew takes `brewSeconds`. Returns
// true when its slots or fuel changed (a brew started or finished).
bool stepBrewing(const Content& content, BrewingState& stand, f32 dt, f32 brewSeconds);

struct SavedBrewingStand {
    ivec3 voxel{0};
    BrewingState state;
};

std::string encodeBrewingStands(std::span<const SavedBrewingStand> stands, const ItemRegistry& items);

// Malformed lines and unknown items are skipped and reported in `warnings`.
std::vector<SavedBrewingStand> decodeBrewingStands(std::string_view text, const ItemRegistry& items,
                                                   std::vector<std::string>* warnings = nullptr);

} // namespace dc::items
