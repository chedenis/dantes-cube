#pragma once
// One FrameArena per job thread, for per-frame scratch inside jobs without
// locks or heap allocation. Reset all of them once per frame, on the main
// thread, after every job that used them has been waited on.
//
//     ThreadFrameArenas scratch(jobs, 1 << 20);
//     jobs.parallelFor(n, 64, [&](u32 b, u32 e) {
//         FrameArena& a = scratch.local();
//         auto tmp = a.allocateArray<u32>(e - b);
//         ...
//     });
//     ...end of frame: scratch.resetAll();

#include <vector>

#include "dc/core/arena.hpp"
#include "dc/core/jobs.hpp"

namespace dc {

class ThreadFrameArenas : NonCopyable {
public:
    ThreadFrameArenas(const JobSystem& jobs, usize bytesPerThread);

    // The calling job thread's arena.
    FrameArena& local();
    FrameArena& at(u32 threadIndex);

    void resetAll();
    usize threadCount() const { return m_arenas.size(); }
    // Largest highWater() of any thread since construction (for sizing budgets).
    usize highWater() const;

private:
    const JobSystem* m_jobs;
    std::vector<FrameArena> m_arenas;
};

} // namespace dc
