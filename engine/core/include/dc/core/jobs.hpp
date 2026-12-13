#pragma once
// Job system interface (frozen). Backed by enkiTS (WS6): work-stealing worker
// threads, and the thread that created the JobSystem helps while it waits.
// One JobSystem per process; only its own threads may submit or wait.
//
// Rules for job code: no locks on hot paths, no heap allocation per job beyond
// the task closure, and jobs must not block on other jobs except via wait().

#include <functional>
#include <memory>

#include "dc/core/types.hpp"

namespace dc {

// Opaque handle to a submitted job (or group of jobs). Cheap to copy.
class JobHandle {
public:
    JobHandle() = default;
    bool valid() const { return m_state != nullptr; }

private:
    friend class JobSystem;
    std::shared_ptr<void> m_state;
};

enum class JobPriority : u8 { High = 0, Normal, Low };

struct JobSystemDesc {
    u32 workerThreads = 0; // 0 = hardware threads - 1 (at least 1)
};

class JobSystem : NonCopyable {
public:
    using Task = std::function<void()>;
    // Called once per index range; [begin, end) is a sub-range of [0, count).
    using RangeTask = std::function<void(u32 begin, u32 end)>;

    explicit JobSystem(const JobSystemDesc& desc = {});
    ~JobSystem();

    JobHandle submit(Task task, JobPriority priority = JobPriority::Normal);

    // Splits [0, count) into chunks of at least minRange and runs them in parallel.
    JobHandle parallelFor(u32 count, u32 minRange, RangeTask task, JobPriority priority = JobPriority::Normal);

    // Blocks until the job is done. The calling thread helps run pending jobs while waiting.
    void wait(const JobHandle& handle);
    bool isDone(const JobHandle& handle) const;

    // Total threads that run jobs, including the main thread.
    u32 threadCount() const;

    // Index of the calling thread in [0, threadCount()): 0 is the thread that
    // created the JobSystem. Use it to pick per-thread scratch (ThreadFrameArenas).
    // Only valid on this JobSystem's own threads.
    u32 currentThreadIndex() const;

private:
    struct Impl;
    std::unique_ptr<Impl> m_impl;
};

} // namespace dc
