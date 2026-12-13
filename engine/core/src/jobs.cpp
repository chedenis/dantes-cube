// WS0 stub: synchronous job system. Every job runs on the calling thread
// inside submit()/parallelFor(), so handles are always done. WS6 replaces this
// file with an enkiTS-backed implementation; the header stays the same.

#include "dc/core/jobs.hpp"

#include <algorithm>

namespace dc {

struct JobSystem::Impl {
    u32 threads = 1;
};

namespace {
struct DoneState {};
} // namespace

JobSystem::JobSystem(const JobSystemDesc& desc) : m_impl(std::make_unique<Impl>()) {
    (void)desc;
    m_impl->threads = 1;
}

JobSystem::~JobSystem() = default;

JobHandle JobSystem::submit(Task task, JobPriority) {
    if (task)
        task();
    JobHandle h;
    h.m_state = std::make_shared<DoneState>();
    return h;
}

JobHandle JobSystem::parallelFor(u32 count, u32 minRange, RangeTask task, JobPriority) {
    const u32 step = std::max<u32>(minRange, 1);
    for (u32 begin = 0; begin < count; begin += step)
        task(begin, std::min(count, begin + step));
    JobHandle h;
    h.m_state = std::make_shared<DoneState>();
    return h;
}

void JobSystem::wait(const JobHandle&) {}
bool JobSystem::isDone(const JobHandle&) const { return true; }
u32 JobSystem::threadCount() const { return m_impl->threads; }

} // namespace dc
