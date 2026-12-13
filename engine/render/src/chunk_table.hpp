#pragma once
// ChunkTable: CPU bookkeeping for resident chunk meshes.
//
// Maps ChunkCoord -> slot (an index into the GPU chunk table, 0..maxChunks-1)
// with an open-addressing hash table, and each slot -> its range in the mesh
// arena. Everything is preallocated: upload and remove never touch the heap.

#include <vector>

#include "dc/core/types.hpp"
#include "dc/world/coords.hpp"
#include "range_allocator.hpp"

namespace dc::render {

inline constexpr u32 kNoSlot = RangeAllocator::kInvalid;

struct ChunkSlot {
    world::ChunkCoord coord;
    RangeAllocator::Allocation range; // in quads
    u32 quadCount = 0;
    bool live = false;
};

class ChunkTable {
public:
    ChunkTable(u32 maxChunks, u32 arenaQuads);

    struct Placement {
        u32 slot = kNoSlot;
        u32 firstQuad = 0; // arena offset in quads
        bool ok() const { return slot != kNoSlot; }
    };

    // Places (or replaces) a chunk's mesh of quadCount quads. Fails when the
    // slot table or the arena is full; the previous mesh is then removed.
    Placement place(world::ChunkCoord coord, u32 quadCount);
    // Returns the freed slot, or kNoSlot if the chunk was not resident.
    u32 remove(world::ChunkCoord coord);

    u32 find(world::ChunkCoord coord) const;
    const ChunkSlot& slot(u32 s) const { return m_slots[s]; }

    u32 residentCount() const { return m_resident; }
    u32 maxChunks() const { return static_cast<u32>(m_slots.size()); }
    // Highest slot index ever used + 1 (the cull dispatch size).
    u32 slotHighWater() const { return m_highWater; }
    const RangeAllocator& arena() const { return m_arena; }

private:
    u32 probeStart(world::ChunkCoord c) const;
    void eraseKey(u32 bucket);

    std::vector<ChunkSlot> m_slots;
    std::vector<u32> m_freeSlots;
    std::vector<u32> m_buckets; // slot index or kNoSlot; size is a power of two
    u32 m_mask = 0;
    u32 m_resident = 0;
    u32 m_highWater = 0;
    RangeAllocator m_arena;
};

} // namespace dc::render
