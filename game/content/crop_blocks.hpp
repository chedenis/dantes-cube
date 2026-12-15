#pragma once
// Farming: crops planted on farmland that ripen stage by stage (wheat,
// carrots, potatoes and glowberries). Each stage is its own cross-shaped
// block, `<crop>_crop` (just planted) up to `<crop>_crop_3` (ripe). Players
// plant them from seed items (wheat_seeds, carrot, potato, glowberry; see
// the [item] sections of game/assets/data/content.dcc) and harvest them by
// breaking: ripe crops give produce plus seeds, unripe ones the seed back.
// Growth runs through the Sim's GrowthRules (game::makeCropGrowth); water
// within four blocks of the farmland makes them grow about three times faster.
#include <array>
#include <memory>

#include "dc/sim/growth.hpp"
#include "dc/world/block.hpp"

namespace dc::game {

inline constexpr u32 kCropStages = 4; // 0 = planted .. 3 = ripe

struct CropBlocks {
    // stages[s] for s = 0..kCropStages-1.
    std::array<world::BlockId, kCropStages> wheat{}, carrot{}, potato{}, glowberry{};
};

// Registers the crop stage blocks (after the saplings: texture layer order).
// Ripe glowberries glow a little (light 9).
CropBlocks registerCropBlocks(world::BlockRegistry& registry);

// Seconds per stage on watered farmland: a crop ripens in 3 stages, so about
// 2.5 to 5 minutes from seed when watered, roughly three times that dry.
inline constexpr f32 kCropStageMinSeconds = 50.0f;
inline constexpr f32 kCropStageMaxSeconds = 100.0f;
// How far (blocks, horizontally) water hydrates farmland, at its level or one above.
inline constexpr i32 kHydrateReach = 4;

// Growth rules for the crops: a stage only grows on farmland, and on dry
// farmland it advances one attempt in three. canStay: crops need farmland
// directly below.
std::shared_ptr<const sim::GrowthRules> makeCropGrowth(const world::BlockRegistry& registry);

// Every growing thing in the game: saplings (game::makeTreeGrowth), crops and
// the other food plants (game::makePlantGrowth: sugar cane, melon and pumpkin stems).
// What the server, client and agent mains set as SimConfig::growth.
std::shared_ptr<const sim::GrowthRules> makeGameGrowth(const world::BlockRegistry& registry);

} // namespace dc::game
