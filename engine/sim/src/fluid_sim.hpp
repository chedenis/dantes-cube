#pragma once
// Server-authoritative water and lava flow (private to dc::sim).
//
// Only active cells cost anything. A cell is scheduled when it or a neighbour
// changes (player edit, flow, chunk load that exposes fluid to open space),
// for `flowTicks(fluid)` ticks later. Each tick steps due cells in a fixed
// order (due tick, then chunk, then voxel index inside the chunk), at most
// `budget` of them; the rest stay queued for the next tick. Given the same
// world and the same edits, the result is identical on every run and
// platform: no randomness, no hash-order iteration, no floats.
//
// Rules (water / lava; lava reaches 3 instead of 7 and is 6x slower):
//   * Falls straight down first. A falling column is full (level 8).
//   * On support (anything that is not open below), spreads sideways one
//     level weaker, toward the nearest drop within 4 voxels (2 for lava) if
//     there is one, else in all four directions.
//   * A flowing cell re-derives its level from its strongest neighbour each
//     step and dries up when nothing feeds it.
//   * Water: a flowing cell with two source neighbours on support becomes a
//     source (infinite water pools).
//   * Lava touching water (side or above): a lava source becomes obsidian,
//     flowing lava becomes cobblestone. Lava flowing into water makes stone.
// Waterlogged plants act as water sources that never change.

#include <map>
#include <set>
#include <unordered_map>
#include <vector>

#include "dc/net/protocol.hpp"
#include "dc/world/fluid.hpp"
#include "dc/world/world.hpp"

namespace dc::sim {

class FluidSim {
public:
    explicit FluidSim(const world::BlockRegistry& registry);

    bool enabled() const { return m_blocks.valid(); }

    // A block changed at `v`: wake it and its six neighbours (if they hold fluid).
    void onBlockChanged(const world::World& world, ivec3 v, net::Tick now);
    // A chunk was inserted: schedules its fluid cells that border open space
    // (inside the chunk or against loaded neighbours), and the neighbours'
    // fluid cells on the shared faces.
    void onChunkLoaded(const world::World& world, world::ChunkCoord c, net::Tick now);
    // Drops queued cells of a chunk that left the world.
    void onChunkUnloaded(world::ChunkCoord c);

    // Steps due cells, writes the results to the world and appends them to
    // `edits` (cause = kInvalidPlayer). Returns how many cells were stepped.
    u32 step(world::World& world, net::Tick now, u32 budget, std::vector<net::BlockEdit>& edits);

    usize pending() const { return m_queue.size(); }

private:
    struct Entry {
        net::Tick due;
        ivec3 chunk;
        u32 index; // local voxel index in the chunk
        bool operator<(const Entry& o) const;
    };
    struct Cell {
        world::Fluid fluid = world::Fluid::None;
        u8 level = 0;          // 1..8
        bool source = false;   // source or waterlogged plant
        bool permanent = false; // waterlogged plant: never changes
        bool falling = false;
    };

    Cell cellOf(world::BlockId b) const;
    bool isOpen(world::BlockId b) const; // air: flow may enter
    void schedule(ivec3 v, net::Tick due);
    void scheduleAround(const world::World& world, ivec3 v, net::Tick now);
    void set(world::World& world, ivec3 v, world::BlockId b, net::Tick now, std::vector<net::BlockEdit>& edits);
    void update(world::World& world, ivec3 v, net::Tick now, std::vector<net::BlockEdit>& edits);
    // Flows `fluid` at `level` into the neighbour `n` if it can.
    void flowInto(world::World& world, ivec3 n, world::Fluid fluid, u8 level, bool falling, net::Tick now,
                  std::vector<net::BlockEdit>& edits);
    // Horizontal directions (0..3) toward the nearest drop within reach; bit mask.
    u32 spreadDirections(const world::World& world, ivec3 v, world::Fluid fluid) const;
    bool canPass(const world::World& world, ivec3 v, world::Fluid fluid) const;

    const world::BlockRegistry& m_registry;
    world::FluidBlocks m_blocks;
    world::BlockId m_obsidian = world::kInvalidBlock;
    world::BlockId m_cobblestone = world::kInvalidBlock;
    world::BlockId m_stone = world::kInvalidBlock;
    std::vector<Cell> m_cells; // per BlockId

    std::set<Entry> m_queue;
    std::unordered_map<u64, net::Tick> m_scheduled; // voxel key -> earliest due tick queued
};

} // namespace dc::sim
