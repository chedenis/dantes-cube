#pragma once
// Allocators for the "no heap allocation per frame" rule.
//
// FrameArena: bump allocator reset once per frame (or per job). Allocation is
//   a pointer bump; nothing is freed individually; destructors are NOT run, so
//   only store trivially destructible data in it.
// Pool<T>: fixed-capacity free list of same-sized objects (e.g. mesh jobs).

#include <cstring>
#include <memory>
#include <new>
#include <span>
#include <type_traits>
#include <vector>

#include "dc/core/assert.hpp"
#include "dc/core/types.hpp"

namespace dc {

class FrameArena : NonCopyable {
public:
    explicit FrameArena(usize capacityBytes);
    ~FrameArena();
    FrameArena(FrameArena&&) noexcept;
    FrameArena& operator=(FrameArena&&) noexcept;

    // Returns nullptr when the arena is exhausted (callers decide whether that is fatal).
    void* allocate(usize bytes, usize alignment = alignof(std::max_align_t));

    template <class T> T* create() {
        static_assert(std::is_trivially_destructible_v<T>, "FrameArena never runs destructors");
        void* p = allocate(sizeof(T), alignof(T));
        return p ? ::new (p) T{} : nullptr;
    }

    template <class T> std::span<T> allocateArray(usize count) {
        static_assert(std::is_trivially_destructible_v<T>, "FrameArena never runs destructors");
        if (count == 0)
            return {};
        void* p = allocate(sizeof(T) * count, alignof(T));
        if (!p)
            return {};
        T* first = static_cast<T*>(p);
        for (usize i = 0; i < count; ++i)
            ::new (first + i) T{};
        return {first, count};
    }

    void reset() { m_used = 0; }
    usize used() const { return m_used; }
    usize capacity() const { return m_capacity; }
    usize highWater() const { return m_highWater; }

private:
    std::byte* m_data = nullptr;
    usize m_capacity = 0;
    usize m_used = 0;
    usize m_highWater = 0;
};

// Fixed-capacity object pool. Not thread-safe; give each thread its own.
template <class T> class Pool : NonCopyable {
public:
    explicit Pool(usize capacity) : m_storage(capacity), m_free(capacity) {
        for (usize i = 0; i < capacity; ++i)
            m_free[i] = static_cast<u32>(capacity - 1 - i);
    }
    ~Pool() { DC_ASSERT_MSG(m_live == 0, "Pool destroyed with live objects"); }

    template <class... Args> T* acquire(Args&&... args) {
        if (m_free.empty())
            return nullptr;
        u32 slot = m_free.back();
        m_free.pop_back();
        ++m_live;
        return ::new (m_storage[slot].bytes) T(std::forward<Args>(args)...);
    }

    void release(T* obj) {
        if (!obj)
            return;
        auto* slot = reinterpret_cast<Slot*>(obj);
        DC_ASSERT(slot >= m_storage.data() && slot < m_storage.data() + m_storage.size());
        obj->~T();
        m_free.push_back(static_cast<u32>(slot - m_storage.data()));
        --m_live;
    }

    usize live() const { return m_live; }
    usize capacity() const { return m_storage.size(); }

private:
    struct Slot {
        alignas(T) std::byte bytes[sizeof(T)];
    };
    std::vector<Slot> m_storage;
    std::vector<u32> m_free;
    usize m_live = 0;
};

} // namespace dc
