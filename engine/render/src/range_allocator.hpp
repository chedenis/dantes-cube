#pragma once
// Range allocator for the GPU chunk-mesh arena (CPU-side bookkeeping only).
//
// Hands out [offset, offset + size) ranges of one big buffer, in abstract
// units (the renderer uses quads, 32 bytes each). Free ranges are kept in
// power-of-two size bins and an address-ordered neighbour list, so allocate
// and free are O(bins) with no heap allocation: every node comes from a pool
// sized at construction (a fragmented arena never has more free ranges than
// live allocations + 1).
//
// Allocation searches the first non-empty bin whose ranges are all >= size,
// then falls back to scanning the bin that may hold a fit, so it never fails
// while a single free range is large enough.

#include <array>
#include <limits>
#include <vector>

#include "dc/core/types.hpp"

namespace dc::render {

class RangeAllocator {
public:
    static constexpr u32 kInvalid = std::numeric_limits<u32>::max();

    struct Allocation {
        u32 offset = kInvalid;
        u32 node = kInvalid; // handle for free()
        bool valid() const { return node != kInvalid; }
    };

    // capacity: total units; maxAllocations: live allocations the caller may hold.
    RangeAllocator(u32 capacity, u32 maxAllocations);

    Allocation allocate(u32 size);
    void free(Allocation a);

    u32 capacity() const { return m_capacity; }
    u32 used() const { return m_used; }
    u32 liveAllocations() const { return m_live; }
    u32 freeRangeCount() const { return m_freeRanges; }
    u32 largestFreeRange() const;

private:
    static constexpr u32 kBins = 32;

    struct Node {
        u32 offset = 0;
        u32 size = 0;
        u32 prevAddr = kInvalid; // address-ordered neighbours (free and used)
        u32 nextAddr = kInvalid;
        u32 prevBin = kInvalid; // free-list links inside a bin
        u32 nextBin = kInvalid;
        bool used = false;
    };

    static u32 binOf(u32 size); // floor(log2(size))
    u32 newNode();
    void releaseNode(u32 n);
    void insertFree(u32 n);
    void unlinkFree(u32 n);

    std::vector<Node> m_nodes;
    std::vector<u32> m_spareNodes;
    std::array<u32, kBins> m_binHead{};
    u32 m_capacity = 0;
    u32 m_used = 0;
    u32 m_live = 0;
    u32 m_freeRanges = 0;
};

} // namespace dc::render
