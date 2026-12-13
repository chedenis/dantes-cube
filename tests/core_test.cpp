#include <gtest/gtest.h>

#include <atomic>
#include <filesystem>
#include <string>
#include <vector>

#include "dc/core/arena.hpp"
#include "dc/core/file.hpp"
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
