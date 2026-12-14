#pragma once
// Blocks that grow by themselves: a sapling becomes a tree after a while,
// crops on farmland ripen stage by stage.
// Game content implements the rules (which blocks grow, how long they take,
// what they turn into); the Sim keeps the timers and applies the result as
// ordinary block edits, so clients see a tree appear like any other change.
//
// Timers are not saved: a growing block found in a chunk that loads (from a
// save or freshly generated) starts a new timer, so a sapling left in an
// unloaded area simply grows a while after a player comes back.

#include <functional>
#include <utility>
#include <vector>

#include "dc/core/types.hpp"
#include "dc/world/block.hpp"

namespace dc::sim {

class GrowthRules {
public:
    virtual ~GrowthRules() = default;

    // Whether `block` grows at all (looked up for every placed block and for
    // every block of a loaded chunk: keep it cheap).
    virtual bool grows(world::BlockId block) const = 0;

    // Seconds until `block` grows; `roll` (0..1, from the Sim's random
    // stream) picks within the block's range.
    virtual f32 growSeconds(world::BlockId block, f32 roll) const = 0;

    // What `block` at `pos` turns into, as world (position, block) pairs
    // appended to `out`. `at` reads the world (world::kInvalidBlock where no
    // chunk is loaded). Append nothing when it cannot grow there now (no
    // room, no soil): the Sim tries again after another growSeconds().
    // Must be a pure function of its arguments.
    virtual void grow(const std::function<world::BlockId(ivec3)>& at, ivec3 pos, world::BlockId block, u64 seed,
                      std::vector<std::pair<ivec3, world::BlockId>>& out) const = 0;

    // Whether `block` may stand at `pos`: checked when a player places it
    // (refused when false) and when a block next to it is broken or changed
    // (it breaks too and drops what it would drop). Crops need farmland below.
    // `at` reads the world as in grow(). Default: anywhere.
    virtual bool canStay(const std::function<world::BlockId(ivec3)>& at, ivec3 pos, world::BlockId block) const {
        (void)at;
        (void)pos;
        (void)block;
        return true;
    }
};

} // namespace dc::sim
