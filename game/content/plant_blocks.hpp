#pragma once
// Food plants that are not plain crops (docs/food.md, "Melons, pumpkins and
// sugar cane"):
//   * sugar_cane: a cross-shaped reed on grass, dirt or sand right next to
//     water; grows up to kSugarCaneMaxHeight tall and pops off when its water
//     or the block under it goes.
//   * melon / pumpkin: fruit blocks. Their stems (<fruit>_stem .. _stem_3) are
//     planted from seeds on farmland and ripen like crops; a ripe stem then
//     puts its fruit on a free spot of dirt, grass or farmland beside it,
//     again and again (the stem stays).
// Growth runs through game::makePlantGrowth (part of makeGameGrowth).
#include <array>
#include <memory>

#include "dc/sim/growth.hpp"
#include "dc/world/block.hpp"

namespace dc::game {

inline constexpr u32 kStemStages = 4; // 0 = planted .. 3 = ripe (grows fruit)
inline constexpr i32 kSugarCaneMaxHeight = 3;

struct PlantBlocks {
    world::BlockId sugarCane = world::kInvalidBlock;
    world::BlockId melon = world::kInvalidBlock, pumpkin = world::kInvalidBlock;
    // stages[s] for s = 0..kStemStages-1.
    std::array<world::BlockId, kStemStages> melonStem{}, pumpkinStem{};
};

// Registers sugar_cane, melon, pumpkin, then the melon and pumpkin stem
// stages. After the campfire (registerFoodBlocks): saved ids keep their meaning.
PlantBlocks registerPlantBlocks(world::BlockRegistry& registry);

// Seconds per stem stage on watered farmland (dry farmland: one attempt in
// three, as for crops) and between fruits of a ripe stem.
inline constexpr f32 kStemStageMinSeconds = 50.0f;
inline constexpr f32 kStemStageMaxSeconds = 100.0f;
// Seconds before the top of a sugar cane grows another block.
inline constexpr f32 kSugarCaneMinSeconds = 60.0f;
inline constexpr f32 kSugarCaneMaxSeconds = 120.0f;

// Growth rules for sugar cane and the melon / pumpkin stems. canStay: stems
// need farmland below; sugar cane needs sugar cane below, or grass, dirt,
// sand (any soil it generates on) with water beside that soil.
std::shared_ptr<const sim::GrowthRules> makePlantGrowth(const world::BlockRegistry& registry);

} // namespace dc::game
