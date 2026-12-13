#pragma once
// Fluids (frozen interface): the block ids of every water and lava level and
// the rules every module shares about them (surface height, reach, timing).
//
// A fluid level is part of the block id, like an orientation variant:
//   water             source (never drains), level 8
//   water_falling     flowing straight down a column, level 8
//   water_1..water_7  flowing sideways; 7 next to a source, 1 at the edge
//   lava, lava_falling, lava_1..lava_3   the same for lava (shorter reach)
// Waterlogged plants (seaweed, coral fans) are their own blocks with
// fluid = Water; the flow sim treats them as permanent water sources.
//
// The authoritative flow simulation runs in dc::sim (server only); clients
// just see the block edits it produces.

#include <array>

#include "dc/core/types.hpp"
#include "dc/world/block.hpp"

namespace dc::world {

class World;

inline constexpr u8 kWaterMaxFlow = 7; // flowing water reaches 7 voxels from a source on flat ground
inline constexpr u8 kLavaMaxFlow = 3;  // lava reaches 3

// Sim ticks (30 Hz) between two flow steps of one cell: water spreads 6
// voxels per second, lava 1 per second.
inline constexpr u32 kWaterFlowTicks = 5;
inline constexpr u32 kLavaFlowTicks = 30;

struct FluidBlocks {
    struct Set {
        BlockId source = kInvalidBlock;
        BlockId falling = kInvalidBlock;
        std::array<BlockId, kFluidFull> flowing{}; // [1..maxFlow]; [0] unused (kInvalidBlock)
    };
    Set water;
    Set lava;

    const Set& of(Fluid f) const { return f == Fluid::Lava ? lava : water; }
    // Flowing id for a level in 1..maxFlow(f), or kInvalidBlock.
    BlockId flowing(Fluid f, u8 level) const { return level < kFluidFull ? of(f).flowing[level] : kInvalidBlock; }
    bool valid() const { return water.source != kInvalidBlock && lava.source != kInvalidBlock; }
};

u8 maxFlow(Fluid f);
u32 flowTicks(Fluid f);

// Registers every water and lava level (see above). Names that already exist
// are reused, so it is safe to call after worldgen registered "lava".
FluidBlocks registerFluidBlocks(BlockRegistry& registry);

// The same ids looked up by name; kInvalidBlock where a name is missing.
FluidBlocks findFluidBlocks(const BlockRegistry& registry);

// Height of the fluid surface inside its voxel, in eighths of a metre (1..8;
// 0 = no fluid). A voxel with the same fluid above it is always full.
u8 fluidHeight8(const BlockInfo& info, bool sameFluidAbove);

// True for the fluid level blocks themselves (not waterlogged plants): what
// raycasts pass through, flow may overwrite and placing a block replaces.
// Fluid blocks are registered unbreakable (hardness < 0); plants are not.
inline bool isPureFluid(const BlockInfo& info) {
    return info.fluid != Fluid::None && info.hardness < 0.0f;
}

// Fluid in a voxel; unloaded chunks hold none.
Fluid fluidAt(const World& world, ivec3 voxel);

} // namespace dc::world
