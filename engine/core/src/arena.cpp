#include "dc/core/arena.hpp"

#include <algorithm>
#include <cstdlib>
#include <utility>

namespace dc {
namespace {
constexpr usize kArenaAlignment = 64; // cache line
}

FrameArena::FrameArena(usize capacityBytes) : m_capacity(capacityBytes) {
    if (capacityBytes > 0)
        m_data = static_cast<std::byte*>(::operator new(capacityBytes, std::align_val_t{kArenaAlignment}));
}

FrameArena::~FrameArena() {
    if (m_data)
        ::operator delete(m_data, std::align_val_t{kArenaAlignment});
}

FrameArena::FrameArena(FrameArena&& other) noexcept
    : m_data(std::exchange(other.m_data, nullptr)), m_capacity(std::exchange(other.m_capacity, 0)),
      m_used(std::exchange(other.m_used, 0)), m_highWater(std::exchange(other.m_highWater, 0)) {}

FrameArena& FrameArena::operator=(FrameArena&& other) noexcept {
    if (this != &other) {
        this->~FrameArena();
        ::new (this) FrameArena(std::move(other));
    }
    return *this;
}

void* FrameArena::allocate(usize bytes, usize alignment) {
    DC_ASSERT(alignment != 0 && (alignment & (alignment - 1)) == 0);
    const usize aligned = (m_used + alignment - 1) & ~(alignment - 1);
    if (aligned + bytes > m_capacity)
        return nullptr;
    m_used = aligned + bytes;
    m_highWater = std::max(m_highWater, m_used);
    return m_data + aligned;
}

} // namespace dc
