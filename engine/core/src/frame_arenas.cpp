#include "dc/core/frame_arenas.hpp"

#include <algorithm>

namespace dc {

ThreadFrameArenas::ThreadFrameArenas(const JobSystem& jobs, usize bytesPerThread) : m_jobs(&jobs) {
    m_arenas.reserve(jobs.threadCount());
    for (u32 i = 0; i < jobs.threadCount(); ++i)
        m_arenas.emplace_back(bytesPerThread);
}

FrameArena& ThreadFrameArenas::local() { return at(m_jobs->currentThreadIndex()); }

FrameArena& ThreadFrameArenas::at(u32 threadIndex) {
    DC_ASSERT(threadIndex < m_arenas.size());
    return m_arenas[threadIndex];
}

void ThreadFrameArenas::resetAll() {
    for (FrameArena& a : m_arenas)
        a.reset();
}

usize ThreadFrameArenas::highWater() const {
    usize hw = 0;
    for (const FrameArena& a : m_arenas)
        hw = std::max(hw, a.highWater());
    return hw;
}

} // namespace dc
