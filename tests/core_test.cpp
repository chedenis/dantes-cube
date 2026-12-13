#include <gtest/gtest.h>

#include <atomic>
#include <filesystem>
#include <mutex>
#include <set>
#include <thread>
#include <string>
#include <vector>

#include "dc/core/arena.hpp"
#include "dc/core/file.hpp"
#include "dc/core/frame_arenas.hpp"
#include "dc/core/hash.hpp"
#include "dc/core/jobs.hpp"
#include "dc/core/log.hpp"
#include "dc/core/time.hpp"

using namespace dc;

TEST(FrameArena, AlignsAndResets) {
    FrameArena arena(1024);
    auto* a = static_cast<std::byte*>(arena.allocate(3, 1));
    auto* b = static_cast<std::byte*>(arena.allocate(8, 16));
    ASSERT_NE(a, nullptr);
    ASSERT_NE(b, nullptr);
    EXPECT_EQ(reinterpret_cast<uintptr_t>(b) % 16, 0u);
    EXPECT_GE(arena.used(), 11u);
    arena.reset();
    EXPECT_EQ(arena.used(), 0u);
    EXPECT_GE(arena.highWater(), 11u);
}

TEST(FrameArena, ReturnsNullWhenFull) {
    FrameArena arena(64);
    EXPECT_NE(arena.allocate(64, 1), nullptr);
    EXPECT_EQ(arena.allocate(1, 1), nullptr);
}

TEST(FrameArena, TypedArray) {
    FrameArena arena(4096);
    auto ints = arena.allocateArray<int>(100);
    ASSERT_EQ(ints.size(), 100u);
    for (int v : ints)
        EXPECT_EQ(v, 0);
}

TEST(Pool, AcquireRelease) {
    struct Obj {
        int v;
        explicit Obj(int x) : v(x) {}
    };
    Pool<Obj> pool(2);
    Obj* a = pool.acquire(1);
    Obj* b = pool.acquire(2);
    EXPECT_EQ(pool.acquire(3), nullptr);
    EXPECT_EQ(a->v + b->v, 3);
    pool.release(a);
    Obj* c = pool.acquire(5);
    ASSERT_NE(c, nullptr);
    EXPECT_EQ(c->v, 5);
    pool.release(b);
    pool.release(c);
    EXPECT_EQ(pool.live(), 0u);
}

TEST(FixedTicker, ProducesTicksAtRate) {
    FixedTicker t(30.0);
    t.advance(0.1); // 3 ticks
    int n = 0;
    while (t.consumeTick())
        ++n;
    EXPECT_EQ(n, 3);
}

TEST(FixedTicker, ClampsLongStalls) {
    FixedTicker t(30.0, 5);
    t.advance(10.0);
    int n = 0;
    while (t.consumeTick())
        ++n;
    EXPECT_EQ(n, 5);
}

TEST(Jobs, SubmitAndParallelForRunEverything) {
    JobSystem jobs;
    std::atomic<int> ran{0};
    auto h = jobs.submit([&] { ran++; });
    jobs.wait(h);
    EXPECT_TRUE(jobs.isDone(h));
    std::vector<int> hits(1000, 0);
    auto p = jobs.parallelFor(1000, 64, [&](u32 b, u32 e) {
        for (u32 i = b; i < e; ++i)
            hits[i]++;
    });
    jobs.wait(p);
    EXPECT_EQ(ran.load(), 1);
    for (int h2 : hits)
        EXPECT_EQ(h2, 1);
    EXPECT_GE(jobs.threadCount(), 1u);
}

TEST(Jobs, RunsOnWorkerThreads) {
    JobSystem jobs({.workerThreads = 3});
    EXPECT_EQ(jobs.threadCount(), 4u);
    std::mutex m;
    std::set<std::thread::id> seen;
    std::atomic<int> started{0};
    // Each range blocks until all four have started, which only finishes if
    // four threads run ranges at the same time.
    auto h = jobs.parallelFor(4, 1, [&](u32, u32) {
        started++;
        while (started.load() < 4)
            std::this_thread::yield();
        std::lock_guard lock(m);
        seen.insert(std::this_thread::get_id());
    });
    jobs.wait(h);
    EXPECT_EQ(seen.size(), 4u);
}

TEST(Jobs, ParallelForCoversEveryIndexOnce) {
    JobSystem jobs({.workerThreads = 4});
    std::vector<std::atomic<int>> hits(100'003);
    std::atomic<u32> maxRange{0};
    auto h = jobs.parallelFor(static_cast<u32>(hits.size()), 1000, [&](u32 b, u32 e) {
        ASSERT_LT(b, e);
        for (u32 i = b; i < e; ++i)
            hits[i]++;
        u32 prev = maxRange.load();
        while (e - b > prev && !maxRange.compare_exchange_weak(prev, e - b)) {
        }
    });
    jobs.wait(h);
    for (auto& v : hits)
        ASSERT_EQ(v.load(), 1);
    EXPECT_GE(maxRange.load(), 1000u);
}

TEST(Jobs, NestedSubmitAndWaitFromAJob) {
    JobSystem jobs({.workerThreads = 2});
    std::atomic<int> inner{0};
    auto outer = jobs.submit([&] {
        std::vector<JobHandle> children;
        for (int i = 0; i < 16; ++i)
            children.push_back(jobs.submit([&] { inner++; }));
        for (auto& c : children)
            jobs.wait(c);
    });
    jobs.wait(outer);
    EXPECT_EQ(inner.load(), 16);
}

TEST(Jobs, DroppedHandlesStillRunAndEmptyJobsAreDone) {
    std::atomic<int> ran{0};
    {
        JobSystem jobs({.workerThreads = 2});
        for (int i = 0; i < 1000; ++i)
            (void)jobs.submit([&] { ran++; }, static_cast<JobPriority>(i % 3));
        EXPECT_TRUE(jobs.isDone(jobs.parallelFor(0, 1, [](u32, u32) {})));
        EXPECT_TRUE(jobs.isDone(jobs.submit({})));
        EXPECT_TRUE(jobs.isDone(JobHandle{}));
        jobs.wait(JobHandle{});
    } // destructor waits for everything
    EXPECT_EQ(ran.load(), 1000);
}

TEST(Jobs, IsDoneTurnsTrueWithoutWait) {
    JobSystem jobs({.workerThreads = 1});
    std::atomic<bool> go{false};
    auto h = jobs.submit([&] {
        while (!go.load())
            std::this_thread::yield();
    });
    EXPECT_FALSE(jobs.isDone(h));
    go = true;
    while (!jobs.isDone(h))
        std::this_thread::yield();
    SUCCEED();
}

TEST(Jobs, ThreadIndexIsUniquePerThread) {
    JobSystem jobs({.workerThreads = 3});
    EXPECT_EQ(jobs.currentThreadIndex(), 0u);
    std::mutex m;
    std::set<std::pair<std::thread::id, u32>> pairs;
    auto h = jobs.parallelFor(4096, 1, [&](u32, u32) {
        const u32 idx = jobs.currentThreadIndex();
        ASSERT_LT(idx, jobs.threadCount());
        std::lock_guard lock(m);
        pairs.insert({std::this_thread::get_id(), idx});
    });
    jobs.wait(h);
    std::set<u32> indices;
    std::set<std::thread::id> threads;
    for (auto& [tid, idx] : pairs) {
        indices.insert(idx);
        threads.insert(tid);
    }
    EXPECT_EQ(indices.size(), threads.size()) << "one index per thread";
    EXPECT_EQ(indices.size(), pairs.size());
}

TEST(ThreadFrameArenas, EachThreadGetsItsOwnArena) {
    JobSystem jobs({.workerThreads = 3});
    ThreadFrameArenas scratch(jobs, 64 * 1024);
    ASSERT_EQ(scratch.threadCount(), jobs.threadCount());
    std::atomic<int> failures{0};
    auto h = jobs.parallelFor(10'000, 16, [&](u32 b, u32 e) {
        FrameArena& a = scratch.local();
        auto tmp = a.allocateArray<u32>(e - b);
        if (tmp.size() != e - b)
            failures++;
        for (u32 i = 0; i < tmp.size(); ++i)
            tmp[i] = b + i;
        for (u32 i = 0; i < tmp.size(); ++i)
            if (tmp[i] != b + i)
                failures++;
        a.reset(); // per-range scratch
    });
    jobs.wait(h);
    EXPECT_EQ(failures.load(), 0);
    EXPECT_GE(scratch.highWater(), 16 * sizeof(u32));
    scratch.at(0).allocate(100);
    scratch.resetAll();
    for (u32 i = 0; i < scratch.threadCount(); ++i)
        EXPECT_EQ(scratch.at(i).used(), 0u);
}

TEST(Hash, DeterministicAndSpread) {
    static_assert(mix64(1) == mix64(1));
    EXPECT_NE(hashIvec3(0, 0, 0), hashIvec3(1, 0, 0));
    EXPECT_NE(hashIvec3(1, 0, 0), hashIvec3(0, 1, 0));
    // Pinned value: worldgen depends on this never changing across platforms.
    EXPECT_EQ(mix64(0), 0xE220A8397B1DCDAFull);
}

TEST(File, AtomicWriteAndRead) {
    const auto dir = std::filesystem::temp_directory_path() / "dc_core_test";
    const auto path = dir / "hello.txt";
    ASSERT_TRUE(fs::writeTextAtomic(path, "hello voxel"));
    auto text = fs::readText(path);
    ASSERT_TRUE(text.has_value());
    EXPECT_EQ(*text, "hello voxel");
    EXPECT_FALSE(fs::readBinary(dir / "missing.bin").has_value());
    std::filesystem::remove_all(dir);
    EXPECT_FALSE(fs::executableDir().empty());
}

namespace {
std::vector<std::string>* g_captured = nullptr;
void captureSink(LogLevel, std::string_view msg) { g_captured->emplace_back(msg); }
} // namespace

TEST(Log, FormatsAndFilters) {
    std::vector<std::string> lines;
    g_captured = &lines;
    log::setSink(&captureSink);
    const LogLevel old = log::level();
    log::setLevel(LogLevel::Info);
    DC_LOG_DEBUG("hidden {}", 1);
    DC_LOG_INFO("chunk {} at {:.1f}", 7, 1.5);
    log::setLevel(old);
    log::setSink(nullptr);
    ASSERT_EQ(lines.size(), 1u);
    EXPECT_EQ(lines[0], "chunk 7 at 1.5");
}
