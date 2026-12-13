// JobSystem on enkiTS (WS6). Work-stealing scheduler with one worker per
// hardware thread minus the main thread, which joins in while it waits.
//
// Lifetime: every submitted job is an enki::ITaskSet owned by a shared_ptr.
// The JobHandle holds one reference; the submitting thread's in-flight list
// holds another until the job completes, so dropping a handle early is safe.
// Each enkiTS thread only touches its own list, so submit() takes no lock.
//
// Only threads that belong to this JobSystem (the thread that created it and
// its workers) may call submit/parallelFor/wait. Run one JobSystem per process.

#include "dc/core/jobs.hpp"

#include <TaskScheduler.h>

#include <algorithm>
#include <cstddef>
#include <string>
#include <utility>
#include <vector>

#include "dc/core/assert.hpp"
#include "dc/core/profile.hpp"

namespace dc {
namespace {

enki::TaskPriority toEnki(JobPriority p) {
    // enkiTS is built with 3 priorities by default; clamp in case it has fewer.
    const u32 wanted = static_cast<u32>(p);
    const u32 last = static_cast<u32>(enki::TASK_PRIORITY_NUM) - 1;
    return static_cast<enki::TaskPriority>(std::min(wanted, last));
}

struct JobState final : enki::ITaskSet {
    JobSystem::Task task;
    JobSystem::RangeTask range;
    bool submitted = false;

    void ExecuteRange(enki::TaskSetPartition part, uint32_t) override {
        if (task) {
            DC_PROFILE_ZONE_NAMED("job");
            task();
        } else {
            DC_PROFILE_ZONE_NAMED("job.range");
            range(part.start, part.end);
        }
    }

    bool done() const { return !submitted || GetIsComplete(); }
};

#if defined(DC_WITH_TRACY)
void nameWorkerThread(uint32_t threadNum) {
    // Tracy copies the name, so a temporary string is fine.
    const std::string name = "Job worker " + std::to_string(threadNum);
    DC_PROFILE_THREAD_NAME(name.c_str());
}
#endif

} // namespace

struct JobSystem::Impl {
    enki::TaskScheduler scheduler;
    // Indexed by enkiTS thread number; each entry is only touched by its thread.
    // Padded to a cache line so threads do not false-share list headers
    // (padding by hand: alignas trips MSVC C4324 under /W4 /WX).
    struct InFlight {
        std::vector<std::shared_ptr<JobState>> jobs;
        std::byte pad[64 - sizeof(std::vector<std::shared_ptr<JobState>>) % 64]{};
    };
    std::vector<InFlight> inFlight;

    void track(std::shared_ptr<JobState> job) {
        const u32 t = scheduler.GetThreadNum();
        DC_ASSERT_MSG(t < inFlight.size(), "submit() from a thread outside this JobSystem");
        auto& list = inFlight[t].jobs;
        std::erase_if(list, [](const std::shared_ptr<JobState>& j) { return j->GetIsComplete(); });
        list.push_back(std::move(job));
    }
};

JobSystem::JobSystem(const JobSystemDesc& desc) : m_impl(std::make_unique<Impl>()) {
    u32 workers = desc.workerThreads;
    if (workers == 0) {
        const u32 hw = enki::GetNumHardwareThreads();
        workers = hw > 1 ? hw - 1 : 1;
    }
    enki::TaskSchedulerConfig config;
    config.numTaskThreadsToCreate = workers;
#if defined(DC_WITH_TRACY)
    config.profilerCallbacks.threadStart = &nameWorkerThread;
#endif
    m_impl->scheduler.Initialize(config);
    m_impl->inFlight.resize(m_impl->scheduler.GetNumTaskThreads());
    DC_PROFILE_THREAD_NAME("Main");
}

JobSystem::~JobSystem() {
    m_impl->scheduler.WaitforAllAndShutdown();
    m_impl->inFlight.clear();
}

JobHandle JobSystem::submit(Task task, JobPriority priority) {
    auto job = std::make_shared<JobState>();
    JobHandle h;
    h.m_state = job;
    if (!task)
        return h; // nothing to run: already done
    job->task = std::move(task);
    job->m_SetSize = 1;
    job->m_Priority = toEnki(priority);
    job->submitted = true;
    m_impl->scheduler.AddTaskSetToPipe(job.get());
    m_impl->track(std::move(job));
    return h;
}

JobHandle JobSystem::parallelFor(u32 count, u32 minRange, RangeTask task, JobPriority priority) {
    auto job = std::make_shared<JobState>();
    JobHandle h;
    h.m_state = job;
    if (count == 0 || !task)
        return h;
    job->range = std::move(task);
    job->m_SetSize = count;
    job->m_MinRange = std::max<u32>(minRange, 1);
    job->m_Priority = toEnki(priority);
    job->submitted = true;
    m_impl->scheduler.AddTaskSetToPipe(job.get());
    m_impl->track(std::move(job));
    return h;
}

void JobSystem::wait(const JobHandle& handle) {
    if (!handle.valid())
        return;
    auto* job = static_cast<JobState*>(handle.m_state.get());
    if (job->done())
        return;
    DC_PROFILE_ZONE_NAMED("JobSystem::wait");
    m_impl->scheduler.WaitforTask(job);
}

bool JobSystem::isDone(const JobHandle& handle) const {
    if (!handle.valid())
        return true;
    return static_cast<const JobState*>(handle.m_state.get())->done();
}

u32 JobSystem::threadCount() const { return m_impl->scheduler.GetNumTaskThreads(); }

u32 JobSystem::currentThreadIndex() const {
    const u32 t = m_impl->scheduler.GetThreadNum();
    DC_ASSERT_MSG(t < m_impl->inFlight.size(), "currentThreadIndex() from a thread outside this JobSystem");
    return t;
}

} // namespace dc
