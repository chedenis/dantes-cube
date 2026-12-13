#include "chunk_table.hpp"

#include <algorithm>
#include <bit>

#include "dc/core/assert.hpp"

namespace dc::render {

ChunkTable::ChunkTable(u32 maxChunks, u32 arenaQuads) : m_arena(arenaQuads, maxChunks) {
    m_slots.resize(maxChunks);
    m_freeSlots.reserve(maxChunks);
    for (u32 i = maxChunks; i-- > 0;)
        m_freeSlots.push_back(i);
    // Load factor <= 0.5 keeps linear probes short.
    const u32 buckets = std::bit_ceil(std::max(2u * maxChunks, 16u));
    m_buckets.assign(buckets, kNoSlot);
    m_mask = buckets - 1;
}

u32 ChunkTable::probeStart(world::ChunkCoord c) const {
    return static_cast<u32>(world::ChunkCoordHash{}(c)) & m_mask;
}

u32 ChunkTable::find(world::ChunkCoord coord) const {
    for (u32 b = probeStart(coord);; b = (b + 1) & m_mask) {
        const u32 s = m_buckets[b];
        if (s == kNoSlot)
            return kNoSlot;
        if (m_slots[s].coord == coord)
            return s;
    }
}

void ChunkTable::eraseKey(u32 bucket) {
    // Backward-shift deletion: no tombstones, probes stay short forever.
    u32 hole = bucket;
    for (u32 b = (hole + 1) & m_mask;; b = (b + 1) & m_mask) {
        const u32 s = m_buckets[b];
        if (s == kNoSlot)
            break;
        const u32 home = probeStart(m_slots[s].coord);
        // Move s into the hole if its home is not in (hole, b] cyclically.
        const bool between = hole <= b ? (home > hole && home <= b) : (home > hole || home <= b);
        if (!between) {
            m_buckets[hole] = s;
            hole = b;
        }
    }
    m_buckets[hole] = kNoSlot;
}

ChunkTable::Placement ChunkTable::place(world::ChunkCoord coord, u32 quadCount) {
    DC_ASSERT(quadCount > 0);
    u32 s = find(coord);
    if (s != kNoSlot) {
        // Replace in place: keep the slot, swap the arena range.
        ChunkSlot& slot = m_slots[s];
        m_arena.free(slot.range);
        slot.range = m_arena.allocate(quadCount);
        if (!slot.range.valid()) {
            remove(coord);
            return {};
        }
        slot.quadCount = quadCount;
        return {s, slot.range.offset};
    }

    if (m_freeSlots.empty())
        return {};
    const RangeAllocator::Allocation range = m_arena.allocate(quadCount);
    if (!range.valid())
        return {};

    s = m_freeSlots.back();
    m_freeSlots.pop_back();
    ChunkSlot& slot = m_slots[s];
    slot.coord = coord;
    slot.range = range;
    slot.quadCount = quadCount;
    slot.live = true;
    u32 b = probeStart(coord);
    while (m_buckets[b] != kNoSlot)
        b = (b + 1) & m_mask;
    m_buckets[b] = s;
    ++m_resident;
    m_highWater = std::max(m_highWater, s + 1);
    return {s, range.offset};
}

u32 ChunkTable::remove(world::ChunkCoord coord) {
    for (u32 b = probeStart(coord);; b = (b + 1) & m_mask) {
        const u32 s = m_buckets[b];
        if (s == kNoSlot)
            return kNoSlot;
        if (m_slots[s].coord != coord)
            continue;
        eraseKey(b);
        ChunkSlot& slot = m_slots[s];
        m_arena.free(slot.range);
        slot = ChunkSlot{};
        m_freeSlots.push_back(s);
        --m_resident;
        return s;
    }
}

} // namespace dc::render
