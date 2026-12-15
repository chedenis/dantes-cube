#pragma once
// Animal husbandry blocks (workstream J): the wool colours sheep can be dyed
// and sheared in, as cloth blocks beside the town's cloth_white, cloth_red
// and cloth_blue. Registered after every older block so saved ids keep their
// meaning (docs/husbandry.md).
#include "dc/world/block.hpp"

namespace dc::game {

struct HusbandryBlocks {
    world::BlockId clothYellow = world::kInvalidBlock;
    world::BlockId clothPink = world::kInvalidBlock;
    world::BlockId clothPurple = world::kInvalidBlock;
    world::BlockId clothGreen = world::kInvalidBlock;
    world::BlockId clothBlack = world::kInvalidBlock;
};

HusbandryBlocks registerHusbandryBlocks(world::BlockRegistry& registry);

} // namespace dc::game
