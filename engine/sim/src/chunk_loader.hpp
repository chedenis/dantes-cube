#pragma once
// Background chunk loading and generation (private to dc::sim).
//
// The Sim asks for chunks it wants (nearest first); worker threads load each
// one from the save, or generate it when the save has none, and hand the
// result back. The Sim collects finished chunks at the start of its chunk
// streaming each tick and adds them to the world on the sim thread, so
// everything that reacts to a new chunk (signs, chests, fluids, structures)
// still runs there.
//
// Workers use plain threads, not the JobSystem: the Sim may run on a thread
// of its own, and only the JobSystem's own threads may submit jobs.
//
// Store access is serialised: wrap the save with lockedStore() and hand the
// same object to the loader and to everything else that uses it.

#include <condition_variable>
#include <deque>
#include <memory>
#include <mutex>
#include <thread>
#include <unordered_set>
#include <vector>

#include "dc/core/types.hpp"
#include "dc/world/chunk.hpp"
#include "dc/world/region.hpp"
#include "dc/worldgen/generator.hpp"

namespace dc::sim {

// A RegionStore that takes a lock around every call, so loader threads can
// read the save while the sim thread writes to it.
std::unique_ptr<world::RegionStore> lockedStore(std::unique_ptr<world::RegionStore> inner);

class ChunkLoader : NonCopyable {
public:
    struct Loaded {
        world::ChunkCoord coord;
        world::ChunkData data;
        bool fromSave = false; // false: freshly generated
    };

    // `generator` and `store` (may be null) must outlive the loader, and
    // `store` must be safe to call from several threads (lockedStore()).
    ChunkLoader(u32 threads, const worldgen::Generator& generator, world::RegionStore* store);
    ~ChunkLoader(); // drops queued work, waits for running work, joins

    // Queues `c` unless it is already queued, running or finished but not
    // yet collected. Returns false when it was already there.
    bool request(world::ChunkCoord c);
    bool isPending(world::ChunkCoord c) const;
    // Chunks requested and not yet collected.
    usize pendingCount() const;
    // Drops queued chunks that `keep` rejects (the player moved away before a
    // worker started them). Running and finished ones are left alone.
    template <class Keep> void prune(Keep&& keep) {
        std::lock_guard lock(m_mutex);
        std::erase_if(m_queue, [&](world::ChunkCoord c) {
            if (keep(c))
                return false;
            m_pending.erase(c);
            return true;
        });
    }
    // Moves finished chunks into `out` (appended), oldest first.
    void collect(std::vector<Loaded>& out);

    u32 threadCount() const { return static_cast<u32>(m_threads.size()); }

private:
    void run();

    const worldgen::Generator& m_generator;
    world::RegionStore* m_store;
    mutable std::mutex m_mutex;
    std::condition_variable m_wake;
    std::deque<world::ChunkCoord> m_queue;
    std::unordered_set<world::ChunkCoord, world::ChunkCoordHash> m_pending; // queued, running or finished
    std::vector<Loaded> m_done;
    bool m_stop = false;
    std::vector<std::thread> m_threads;
};

} // namespace dc::sim
