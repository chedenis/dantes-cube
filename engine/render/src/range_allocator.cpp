#include "range_allocator.hpp"

#include <algorithm>
#include <bit>

#include "dc/core/assert.hpp"

namespace dc::render {

RangeAllocator::RangeAllocator(u32 capacity, u32 maxAllocations) : m_capacity(capacity) {
    // Free ranges <= live + 1, so 2 * max + 1 nodes always suffice.
    const u32 poolSize = maxAllocations * 2u + 1u;
    m_nodes.resize(poolSize);
    m_spareNodes.reserve(poolSize);
    for (u32 i = poolSize; i-- > 0;)
        m_spareNodes.push_back(i);
    m_binHead.fill(kInvalid);
    if (capacity > 0) {
        const u32 n = newNode();
        m_nodes[n].offset = 0;
        m_nodes[n].size = capacity;
        insertFree(n);
    }
}

u32 RangeAllocator::binOf(u32 size) { return static_cast<u32>(std::bit_width(size)) - 1u; }

u32 RangeAllocator::newNode() {
    DC_ASSERT_MSG(!m_spareNodes.empty(), "RangeAllocator node pool exhausted");
    const u32 n = m_spareNodes.back();
    m_spareNodes.pop_back();
    m_nodes[n] = Node{};
    return n;
}

void RangeAllocator::releaseNode(u32 n) { m_spareNodes.push_back(n); }

void RangeAllocator::insertFree(u32 n) {
    Node& node = m_nodes[n];
    node.used = false;
    const u32 b = binOf(node.size);
    node.prevBin = kInvalid;
    node.nextBin = m_binHead[b];
    if (node.nextBin != kInvalid)
        m_nodes[node.nextBin].prevBin = n;
    m_binHead[b] = n;
    ++m_freeRanges;
}

void RangeAllocator::unlinkFree(u32 n) {
    Node& node = m_nodes[n];
    if (node.prevBin != kInvalid)
        m_nodes[node.prevBin].nextBin = node.nextBin;
    else
        m_binHead[binOf(node.size)] = node.nextBin;
    if (node.nextBin != kInvalid)
        m_nodes[node.nextBin].prevBin = node.prevBin;
    node.prevBin = node.nextBin = kInvalid;
    --m_freeRanges;
}

RangeAllocator::Allocation RangeAllocator::allocate(u32 size) {
    if (size == 0 || size > m_capacity - m_used || m_spareNodes.empty())
        return {};

    // Bins above binOf(size) only hold ranges >= 2^(bin) > size: any one fits.
    u32 found = kInvalid;
    for (u32 b = binOf(size) + 1; b < kBins && found == kInvalid; ++b)
        found = m_binHead[b];
    if (found == kInvalid) {
        // Same bin as the request: ranges in [2^b, 2^(b+1)) may or may not fit.
        for (u32 n = m_binHead[binOf(size)]; n != kInvalid; n = m_nodes[n].nextBin) {
            if (m_nodes[n].size >= size) {
                found = n;
                break;
            }
        }
    }
    if (found == kInvalid)
        return {};

    unlinkFree(found);
    Node& node = m_nodes[found];
    if (node.size > size) {
        // Split: the tail stays free.
        const u32 tail = newNode();
        Node& t = m_nodes[tail];
        Node& head = m_nodes[found]; // re-fetch: newNode() does not reallocate, but keep it explicit
        t.offset = head.offset + size;
        t.size = head.size - size;
        t.prevAddr = found;
        t.nextAddr = head.nextAddr;
        if (head.nextAddr != kInvalid)
            m_nodes[head.nextAddr].prevAddr = tail;
        head.nextAddr = tail;
        head.size = size;
        insertFree(tail);
    }
    m_nodes[found].used = true;
    m_used += size;
    ++m_live;
    return {m_nodes[found].offset, found};
}

void RangeAllocator::free(Allocation a) {
    if (!a.valid())
        return;
    u32 n = a.node;
    DC_ASSERT(n < m_nodes.size() && m_nodes[n].used);
    m_used -= m_nodes[n].size;
    --m_live;
    m_nodes[n].used = false;

    // Merge with the previous free neighbour.
    const u32 prev = m_nodes[n].prevAddr;
    if (prev != kInvalid && !m_nodes[prev].used) {
        unlinkFree(prev);
        Node& p = m_nodes[prev];
        p.size += m_nodes[n].size;
        p.nextAddr = m_nodes[n].nextAddr;
        if (p.nextAddr != kInvalid)
            m_nodes[p.nextAddr].prevAddr = prev;
        releaseNode(n);
        n = prev;
    }
    // Merge with the next free neighbour.
    const u32 next = m_nodes[n].nextAddr;
    if (next != kInvalid && !m_nodes[next].used) {
        unlinkFree(next);
        Node& cur = m_nodes[n];
        cur.size += m_nodes[next].size;
        cur.nextAddr = m_nodes[next].nextAddr;
        if (cur.nextAddr != kInvalid)
            m_nodes[cur.nextAddr].prevAddr = n;
        releaseNode(next);
    }
    insertFree(n);
}

u32 RangeAllocator::largestFreeRange() const {
    for (u32 b = kBins; b-- > 0;) {
        u32 best = 0;
        for (u32 n = m_binHead[b]; n != kInvalid; n = m_nodes[n].nextBin)
            best = std::max(best, m_nodes[n].size);
        if (best > 0)
            return best;
    }
    return 0;
}

} // namespace dc::render
